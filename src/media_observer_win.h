// media::SystemMediaObserver (Windows / SMTC): watches all Windows System
// Media Transport Controls sessions (WinRT). Selected by
// system_media_observer.h on Windows.
#pragma once
// Included via system_media_observer.h on Windows only.

#include "media.h"

#include <QObject>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <QDateTime>
#include <QLoggingCategory>
#include <QString>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>

#pragma comment(lib, "windowsapp.lib")

Q_DECLARE_LOGGING_CATEGORY(logMedia)

namespace media {

class SystemMediaObserver : public QObject {
    Q_OBJECT
public:
    explicit SystemMediaObserver(QObject* parent = nullptr) : QObject(parent) {}
    ~SystemMediaObserver() override { manager_ = nullptr; }

    void start() {
        if (started_) return;
        started_ = true;
        try {
            manager_ = winrt::Windows::Media::Control::
                GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
        } catch (...) {
            qCWarning(logMedia) << "SMTC: session manager unavailable";
        }
        timer_.setInterval(1000);
        connect(&timer_, &QTimer::timeout, this, &SystemMediaObserver::poll);
        timer_.start();
        poll();
    }

    // PlayPause / Next / Previous (Play and Pause also map to toggle)
    bool send_player_command(const QString& player_id, const QString& method) {
        if (!manager_) return false;
        try {
            const auto sessions = manager_.GetSessions();
            for (uint32_t i = 0; i < sessions.Size(); ++i) {
                const auto session = sessions.GetAt(i);
                if (qstring(session.SourceAppUserModelId()) != player_id) continue;
                if (method == "Next")
                    session.TrySkipNextAsync().get();
                else if (method == "Previous")
                    session.TrySkipPreviousAsync().get();
                else
                    session.TryTogglePlayPauseAsync().get();
                return true;
            }
        } catch (...) {
        }
        return false;
    }

signals:
    void media_updated(const media::PlayerInfo& player, const media::Media& media);
    void progress_tick(const media::PlayerInfo& player, const media::Media& media);
    void player_gone(const QString& player_id);

private slots:
    void poll() {
        if (!manager_) {
            try {
                manager_ = winrt::Windows::Media::Control::
                    GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
            } catch (...) {
                return;
            }
        }
        QSet<QString> seen;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        try {
            const auto sessions = manager_.GetSessions();
            for (uint32_t si = 0; si < sessions.Size(); ++si) {
                const auto session = sessions.GetAt(si);
                const QString id = qstring(session.SourceAppUserModelId());
                if (id.isEmpty()) continue;
                try {
                    const auto playback = session.GetPlaybackInfo();
                    using Status = winrt::Windows::Media::Control::
                        GlobalSystemMediaTransportControlsSessionPlaybackStatus;
                    const Status status = playback.PlaybackStatus();
                    if (status == Status::Closed) continue;
                    const auto props = session.TryGetMediaPropertiesAsync().get();
                    Media m;
                    m.title = qstring(props.Title());
                    m.artist = qstring(props.Artist());
                    m.album = qstring(props.AlbumTitle());
                    m.album_artist = qstring(props.AlbumArtist());
                    if (m.is_empty()) continue;
                    m.playing = status == Status::Playing;
                    const auto tl = session.GetTimelineProperties();
                    const qint64 start_ms = tl.StartTime().count() / 10000;
                    const qint64 end_ms = tl.EndTime().count() / 10000;
                    const qint64 pos_ms = tl.Position().count() / 10000;
                    if (end_ms > start_ms) {
                        m.length_ms = end_ms - start_ms;
                        m.position_ms = qMax<qint64>(0, pos_ms - start_ms);
                    }
                    double rate = 1.0;
                    try {
                        const auto r = playback.PlaybackRate();
                        if (r) rate = r.Value();
                    } catch (...) {
                    }
                    if (rate <= 0.0) rate = 1.0;
                    m.rate = rate;
                    m.position_timestamp_ms = now;
                    m.player_id = id;
                    m.player_name = id;

                    seen.insert(id);
                    PlayerState& st = players_[id];
                    const bool is_new = st.info.id.isEmpty();
                    PlayerInfo info;
                    info.id = id;
                    info.service_id = id;
                    info.bus_name = id;
                    info.name = id;
                    info.enabled = true;
                    bool changed = is_new || st.media.title != m.title
                        || st.media.artist != m.artist || st.media.album != m.album
                        || st.media.playing != m.playing
                        || st.media.length_ms != m.length_ms;
                    if (!changed && m.position_ms && st.media.position_ms && m.playing) {
                        const qint64 expected = *st.media.position_ms
                            + qint64((now - st.media.position_timestamp_ms) * st.media.rate);
                        if (qAbs(*m.position_ms - expected) > 1500) changed = true;
                    }
                    st.info = info;
                    st.media = m;
                    if (changed) emit media_updated(info, m);
                    if (m.playing) {
                        Media tick = m;
                        if (tick.position_ms)
                            *tick.position_ms += qint64((now - tick.position_timestamp_ms) * tick.rate);
                        tick.position_timestamp_ms = now;
                        emit progress_tick(info, tick);
                    }
                } catch (const winrt::hresult_error& e) {
                    qCDebug(logMedia) << "SMTC: session read failed:" << qstring(e.message());
                }
            }
        } catch (const winrt::hresult_error& e) {
            qCDebug(logMedia) << "SMTC: enumerate failed:" << qstring(e.message());
        }
        for (auto it = players_.begin(); it != players_.end();) {
            if (!seen.contains(it.key())) {
                emit player_gone(it.value().info.id);
                it = players_.erase(it);
            } else {
                ++it;
            }
        }
    }

private:
    struct PlayerState {
        PlayerInfo info;
        Media media;
    };

    static QString qstring(const winrt::hstring& h) {
        return QString::fromWCharArray(h.c_str(), int(h.size()));
    }

    bool started_ = false;
    winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager manager_{nullptr};
    QTimer timer_;
    QHash<QString, PlayerState> players_;
};

} // namespace media

