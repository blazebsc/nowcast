// presence::DiscordPresence: consumer that pushes presence via the author's
// own discord-rpc fork (the exact library the original links: multi-client
// support, activity type, status display type, buttons, image URLs).
//
// Formatting mirrors the original's appearance options: profile display text
// (artist / song title / player name / media type), artist and album line
// prefixes, single-line title, paused media handling, buttons. The same
// formatter feeds the settings preview.
//
// Presence updates are rate-limited with the original's two settings keys:
// at most `presence_update_limiter_count` updates per
// `presence_update_limiter_time_frame` ms (sliding window). Unchanged content
// never causes an update; the latest state is queued and flushed when allowed.
#pragma once

#include "media.h"
#include "music_api.h"
#include "settings.h"
#include "presence_format.h"

#include <QObject>
#include <QTimer>
#include <QString>
#include <QVector>
#include <QDateTime>
#include <cstring>
#include <ctime>
#include <functional>
#include <discord_rpc.h>

Q_DECLARE_LOGGING_CATEGORY(logPresence)

namespace presence {

class DiscordPresence : public QObject {
    Q_OBJECT
public:
    DiscordPresence(const QString& application_id,
                    const settings::SettingsManager* settings,
                    QObject* parent = nullptr)
        : QObject(parent), app_id_(application_id), settings_(settings) {
        flush_timer_.setSingleShot(true);
        connect(&flush_timer_, &QTimer::timeout, this, &DiscordPresence::flush_pending);
        std::memset(&handlers_, 0, sizeof(handlers_));
        handlers_.ready = [](const char* ipcPath, const DiscordUser* user) {
            qCInfo(logPresence) << "Discord: connected on" << (ipcPath ? ipcPath : "?")
                                << "as" << (user ? user->username : "?");
            if (ready_hook_) ready_hook_();
            if (state_hook_) state_hook_(true, QString::fromUtf8(user && user->username ? user->username : ""));
        };
        handlers_.disconnected = [](const char* ipcPath, const DiscordUser*, int err, const char* msg) {
            qCInfo(logPresence) << "Discord: disconnected on" << (ipcPath ? ipcPath : "?")
                                << err << (msg ? msg : "");
            if (state_hook_) state_hook_(false, QString());
        };
        handlers_.errored = [](const char* ipcPath, int err, const char* msg) {
            qCWarning(logPresence) << "Discord: error on" << (ipcPath ? ipcPath : "?")
                                   << err << (msg ? msg : "");
        };
        ready_hook_ = [this] { on_ready(); };
        state_hook_ = [this](bool connected, const QString& username) {
            if (connected_ == connected && username_ == username) return;
            connected_ = connected;
            username_ = username;
            emit connection_changed(connected_);
        };
        connect_timer_.setInterval(500);
        connect(&connect_timer_, &QTimer::timeout, this, [] { Discord_RunCallbacks(); });
        if (!discord_disabled_for_process()) {
            connect_timer_.start();
            reconnect();
        }
    }

    // headless tests / screenshots must not touch the user's real Discord
    static bool discord_disabled_for_process() {
        return qEnvironmentVariableIsSet("NOWCAST_DISABLE_DISCORD");
    }

    ~DiscordPresence() override {
        ready_hook_ = nullptr;
        state_hook_ = nullptr;
        Discord_ClearPresence();
        Discord_Shutdown();
    }

    bool connected() const { return connected_; }
    QString username() const { return username_; }

signals:
    void connection_changed(bool connected);

public:
    void set_application_id(const QString& id) {
        if (id == app_id_) return;
        app_id_ = id;
        if (discord_disabled_for_process()) return;
        // never shut down the RPC connection synchronously inside a DBus
        // callback, defer to the event loop
        QTimer::singleShot(0, this, [this] { reconnect(); });
    }

    // presence_update_receiver analog
    void update(const media::Media& m, const std::optional<api::music::AlbumInfo>& album,
                const QString& small_image_url = QString(),
                const QString& large_fallback_url = QString()) {
        last_media_ = m;
        last_album_ = album;
        last_small_image_ = small_image_url;
        last_large_fallback_ = large_fallback_url;
        last_media_valid_ = true;
        const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
        const QString identity = identity_of(m, album);
        bool changed = identity != last_identity_;
        if (!changed && m.position_ms && last_pos_ms_ >= 0) {
            if (m.playing && last_playing_) {
                // compare against the extrapolated position: >1.5 s off = seek
                const qint64 expected = last_pos_ms_
                    + qint64((now_ms - last_pos_wall_ms_) * last_rate_);
                if (qAbs(*m.position_ms - expected) > 1500) changed = true;
            } else if (!m.playing && *m.position_ms != last_pos_ms_) {
                changed = true;
            }
        }
        last_pos_ms_ = m.position_ms.value_or(-1);
        last_pos_wall_ms_ = now_ms;
        last_rate_ = m.rate;
        last_playing_ = m.playing;
        if (!changed) return;
        if (try_publish(m, album, identity, /*force=*/false)) return;
        // rate limited: remember the latest state and flush once allowed
        flush_timer_.start(next_delay_ms_);
    }

    void clear() {
        last_media_valid_ = false;
        last_identity_.clear();
        last_pos_ms_ = -1;
        flush_timer_.stop();
        limiter_.reset();
        Discord_ClearPresence();
    }

private:
    // Everything that changes the *content* of the presence: the formatted
    // fields (so appearance settings apply live), play state and cover. Live
    // position progress does not need an update because timestamps are absolute.
    QString identity_of(const media::Media& m,
                        const std::optional<api::music::AlbumInfo>& album) const {
        const FormattedPresence f = format_presence(*settings_, m, album, 0,
                                                    last_small_image_, last_large_fallback_);
        QString id = f.listening ? QStringLiteral("L") : QStringLiteral("P");
        id += u'\x1f' + f.details + u'\x1f' + f.state + u'\x1f' + f.status_display
              + u'\x1f' + f.large_image + u'\x1f' + f.large_image_link
              + u'\x1f' + f.large_image_text
              + u'\x1f' + f.small_image + u'\x1f' + f.small_image_text
              + u'\x1f' + QString::number(m.playing)
              + u'\x1f' + (f.has_start ? u'1' : u'0')
              + u'\x1f' + (f.has_end ? u'1' : u'0');
        for (int i = 0; i < f.button_count; ++i)
            id += u'\x1f' + f.button_label[i] + u'\x1f' + f.button_url[i];
        return id;
    }

    bool try_publish(const media::Media& m, const std::optional<api::music::AlbumInfo>& album,
                     const QString& identity, bool force) {
        const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
        if (!force) {
            const qint64 delay = limiter_.try_acquire(
                now_ms, settings_->presence_update_limiter_count(),
                settings_->presence_update_limiter_time_frame());
            if (delay > 0) {
                next_delay_ms_ = int(delay);
                return false;
            }
        }
        publish(m, album, identity);
        return true;
    }

    void publish(const media::Media& m, const std::optional<api::music::AlbumInfo>& album,
                 const QString& identity) {
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const FormattedPresence f = format_presence(*settings_, m, album, now,
                                                    last_small_image_, last_large_fallback_);

        DiscordRichPresence p{};
        p.type = f.listening ? DiscordActivityType_Listening : DiscordActivityType_Playing;
        p.status_display_type = f.status_display == "details" ? DiscordStatusDisplayType_Details
                              : f.status_display == "name" ? DiscordStatusDisplayType_Name
                              : DiscordStatusDisplayType_State;

        details_buf_ = f.details.toUtf8();
        state_buf_ = f.state.toUtf8();
        cover_buf_ = f.large_image.toUtf8();
        cover_link_buf_ = f.large_image_link.toUtf8();
        album_buf_ = f.large_image_text.toUtf8();
        small_cover_buf_ = f.small_image.toUtf8();
        small_text_buf_ = f.small_image_text.toUtf8();
        p.details = details_buf_.isEmpty() ? nullptr : details_buf_.constData();
        p.state = state_buf_.isEmpty() ? nullptr : state_buf_.constData();
        // The cover URL is the *image* (assets.large_image; Discord proxies
        // https URLs itself), the album URL is the click target (assets.large_url).
        if (!cover_buf_.isEmpty()) p.largeImageKey = cover_buf_.constData();
        if (!cover_link_buf_.isEmpty()) p.largeImageUrl = cover_link_buf_.constData();
        if (!album_buf_.isEmpty()) p.largeImageText = album_buf_.constData();
        if (!small_cover_buf_.isEmpty()) p.smallImageKey = small_cover_buf_.constData();
        if (!small_text_buf_.isEmpty()) p.smallImageText = small_text_buf_.constData();
        if (f.has_start) p.startTimestamp = f.start_timestamp;
        if (f.has_end) p.endTimestamp = f.end_timestamp;
        qCDebug(logPresence) << "publish timestamps: start" << f.has_start << f.start_timestamp
                            << "end" << f.has_end << f.end_timestamp
                            << "len" << m.length_ms.value_or(-1)
                            << "pos" << m.position_ms.value_or(-1)
                            << "playing" << m.playing;
        for (int i = 0; i < f.button_count && i < 2; ++i) {
            button_label_buf_[i] = f.button_label[i].toUtf8();
            button_url_buf_[i] = f.button_url[i].toUtf8();
            p.buttons[i].label = button_label_buf_[i].constData();
            p.buttons[i].url = button_url_buf_[i].constData();
        }
        last_identity_ = identity;
        Discord_UpdatePresence(&p);
    }

    void flush_pending() {
        if (!last_media_valid_) return;
        const QString identity = identity_of(last_media_, last_album_);
        if (identity == last_identity_) return;
        if (!try_publish(last_media_, last_album_, identity, /*force=*/false))
            flush_timer_.start(qMax(1, next_delay_ms_));
    }

    // The RPC library queues the last presence on newly connected IPC clients;
    // after a reconnect (app id change / Discord restart) push the current state.
    void on_ready() {
        if (!last_media_valid_) return;
        // force: the presence is for a fresh connection, the limiter tracks
        // updates on connections, not connection events
        publish(last_media_, last_album_, identity_of(last_media_, last_album_));
    }

    void reconnect() {
        if (discord_disabled_for_process()) return;
        Discord_Shutdown();
        last_identity_.clear();
        const QByteArray id = app_id_.toUtf8();
        Discord_Initialize(id.constData(), &handlers_, 0, nullptr);
    }

    inline static std::function<void()> ready_hook_;
    inline static std::function<void(bool, const QString&)> state_hook_;
    bool connected_ = false;
    QString username_;

    QString app_id_;
    const settings::SettingsManager* settings_;
    DiscordEventHandlers handlers_{};
    QTimer connect_timer_;
    QTimer flush_timer_;
    int next_delay_ms_ = 1;
    UpdateLimiter limiter_;
    QString last_identity_;
    media::Media last_media_;
    std::optional<api::music::AlbumInfo> last_album_;
    QString last_small_image_;
    QString last_large_fallback_;
    qint64 last_pos_ms_ = -1;
    qint64 last_pos_wall_ms_ = 0;
    double last_rate_ = 1.0;
    bool last_playing_ = false;
    bool last_media_valid_ = false;
    // buffers must stay alive until Discord_UpdatePresence returns (it copies
    // synchronously, but keep them stable members anyway)
    QByteArray details_buf_, state_buf_, cover_buf_, cover_link_buf_, album_buf_;
    QByteArray small_cover_buf_, small_text_buf_;
    QByteArray button_label_buf_[2], button_url_buf_[2];
};

} // namespace presence
