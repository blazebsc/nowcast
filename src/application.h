// Application: top-level wiring, mirrors the original's flow:
// setup() → observers + pipeline + consumer + local API; run() → Qt event loop.
#pragma once

#include "settings.h"
#include "media.h"
#include "system_media_observer.h"
#include "pipeline.h"
#include "music_api.h"
#include "discord_presence.h"
#include "settings_window.h"
#include "local_api.h"
#include "tray.h"
#include "theme.h"
#include "services.h"
#include "i18n.h"
#include "loon_client.h"
#include "brand.h"
#include "stats.h"

#include <QDesktopServices>
#include <QMessageBox>
#include <QPushButton>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QRandomGenerator>
#include <QUrl>
#include <vector>

#include <QApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QTimer>
#include <QHash>
#include <QSet>
#include <QLoggingCategory>

Q_DECLARE_LOGGING_CATEGORY(logApp)

class Application : public QObject {
    Q_OBJECT
public:
    explicit Application(int& argc, char** argv) : QObject() {
        app_ = new QApplication(argc, argv);
        ui::theme::apply_base_font(app_);
        QApplication::setApplicationName(brand::name());
        QApplication::setApplicationDisplayName(brand::name());
        QApplication::setOrganizationName(brand::kSlug);
        QApplication::setWindowIcon(QIcon(":/icons/app-icon.png"));
        QApplication::setQuitOnLastWindowClosed(false);
        settings_ = new settings::SettingsManager();
        stats_ = new stats::StatsService(this);
        i18n_.apply(settings_->language());
        ui::theme::apply(app_, ui::theme::theme_from_setting(settings_->app_theme()),
                         settings_->accent_color());
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged,
                this, [this](Qt::ColorScheme) {
                    if (theme_mode_ == ui::ThemeMode::System)
                        apply_theme(theme_mode_);
                });
#endif
        theme_mode_ = ui::theme_from_string(settings_->ui_theme());
        apply_theme(theme_mode_);

        players_db_ = new services::PlayersDatabase(this);
        connect(players_db_, &services::PlayersDatabase::database_loaded, this,
                &Application::on_players_database_changed);
        connect(players_db_, &services::PlayersDatabase::icon_ready, this,
                &Application::on_players_database_changed);

        loon_ = new api::LoonClient(cover_proxy_url(), this);
        loon_->configure(cover_proxy_url(), settings_->custom_cover_proxy_auth(),
                         settings_->upload_local_covers());
        connect(loon_, &api::LoonClient::urls_invalidated, this, [this] {
            // Old proxy URLs are dead after a loon reconnect. Drop cached
            // proxy results and re-register the current track's cover.
            if (amender_) amender_->clear_cache();
            pick_and_publish();
        });

        pipeline_ = new pipeline::Pipeline(this);
        pipeline_->set_settings(settings_);
        pipeline_->set_consumer([this](const pipeline::PipelineMedia& pm) {
            on_consumed(pm);
        });
        recreate_amender();

        presence_ = new presence::DiscordPresence(
            settings_->discord_application_id(), settings_, this);
        connect(presence_, &presence::DiscordPresence::connection_changed, this,
                [this](bool connected) {
                    if (settings_window_)
                        settings_window_->update_discord_status(connected, presence_->username());
                });

        news_ = new services::NewsService(settings_, this);
        connect(news_, &services::NewsService::news_loaded,
                this, &Application::on_news_loaded);
        news_->refresh();

        updates_ = new services::UpdateService(this);
        connect(updates_, &services::UpdateService::check_started, this, [this] {
            if (settings_window_) settings_window_->set_update_status("Checking for updates…");
        });
        connect(updates_, &services::UpdateService::check_finished, this,
                [this](const QString& tag, const QString& name, const QString& url,
                       const QString& body) {
                    const bool newer = services::version_is_newer(tag, brand::version());
                    if (settings_window_) {
                        settings_window_->set_update_status(
                            newer ? QStringLiteral("Update %1 available").arg(tag)
                                  : QStringLiteral("Up to date (v%1)").arg(brand::version()));
                    }
                    if (QGuiApplication::platformName() == "offscreen") return;
                    if (!newer) {
                        QMessageBox::information(nullptr, "Check for updates",
                            QString("Nowcast %1 is the latest version.").arg(brand::version()));
                        return;
                    }
                    QMessageBox box(nullptr);
                    box.setWindowTitle("Update available");
                    box.setIcon(QMessageBox::Information);
                    box.setText(QStringLiteral("Nowcast %1 is available.").arg(tag));
                    box.setInformativeText(QStringLiteral(
                        "You have version %1 installed. Release notes and downloads are on "
                        "the release page.").arg(brand::version()));
                    if (!body.isEmpty()) box.setDetailedText(body.left(6000));
                    QPushButton* open = box.addButton("Open release page", QMessageBox::AcceptRole);
                    box.addButton("Later", QMessageBox::RejectRole);
                    box.exec();
                    if (box.clickedButton() == open && !url.isEmpty())
                        QDesktopServices::openUrl(QUrl(url));
                });
        connect(updates_, &services::UpdateService::check_failed, this,
                [this](const QString& error) {
                    if (settings_window_) settings_window_->set_update_status("Update check failed");
                    if (QGuiApplication::platformName() == "offscreen") return;
                    QMessageBox::warning(nullptr, "Check for updates",
                                         "Failed to check for updates:\n" + error);
                });

        tray_ = new ui::Tray(this);
        connect(tray_, &ui::Tray::sharing_toggled, this, [this](bool on) {
            settings_->set_discord_enabled(on);
            settings_->save();
            if (!on) clear_published();
            update_tray();
            refresh_settings_window();
        });
        connect(tray_, &ui::Tray::settings_requested, this,
                qOverload<>(&Application::open_settings));
        connect(tray_, &ui::Tray::control_requested, this,
                [this](const QString& method) { control_player(method); });
        save_players_menu();
        update_tray();
        update_status_snapshot();

        // paused media duration timer (original: show_paused_media_duration)
        pause_timer_.setInterval(2000);
        connect(&pause_timer_, &QTimer::timeout, this, &Application::check_paused_limit);
        pause_timer_.start();

        // local API (same endpoints/library as the original)
        if (settings_->local_api_enabled()) {
            local_api_ = new local_api::Server(
                [this] { QMetaObject::invokeMethod(this, "open_settings_q", Qt::QueuedConnection); },
                [this] {
                    QMutexLocker lock(&status_mutex_);
                    return status_snapshot_;
                });
            local_api_->start();
        }

        // Observer last: start() enumerates running players and emits their
        // media synchronously, so every consumer and UI object must exist.
        observer_ = new media::SystemMediaObserver(this);
        connect(observer_, &media::SystemMediaObserver::media_updated,
                this, &Application::on_media_updated);
        connect(observer_, &media::SystemMediaObserver::player_gone,
                this, &Application::on_player_gone);
        connect(observer_, &media::SystemMediaObserver::progress_tick, this,
                [this](const media::PlayerInfo& player, const media::Media& media) {
                    if (stats_) stats_->on_media(player, media);
                });
        observer_->start();

        qCInfo(logApp) << "Application::setup done, waiting for media";
    }

    ~Application() override {
        if (local_api_) { local_api_->stop(); delete local_api_; }
        delete settings_;
    }

    int run() { return app_->exec(); }

    // used by the single-instance path and screenshots
    Q_INVOKABLE void open_settings_q() { open_settings(); }
    void open_settings_category(const QString& id) {
        open_settings();
        if (settings_window_) settings_window_->open_category(id);
    }

    // compatibility helper (called by tools); thread-safe snapshot below
    QJsonObject status_json() const {
        QMutexLocker lock(&status_mutex_);
        return status_snapshot_;
    }

private slots:
    // select_media analog: filters are applied before choosing the winner so a
    // filtered ad never shadows a valid second player and clears old presences
    void on_media_updated(const media::PlayerInfo& player, const media::Media& media) {
        if (!player.enabled) return;
        media::PlayerInfo stored = player;
        stored.service_id = player.id;
        media::Media stored_media = media;
        if (players_db_ && players_db_->loaded()) {
            if (const auto wk = players_db_->lookup(player.id, player.name,
                                                    player.desktop_entry, media.url)) {
                // canonical id/name from the database. For browser tabs this
                // renames the service (firefox) to the site (youtube), for
                // embedded players it maps chromium -> riff, etc.
                stored.id = wk->id;
                stored.name = wk->name;
                stored_media.player_id = wk->id;
                stored_media.player_name = wk->name;
            }
        }
        stored.enabled = settings_->player_enabled(stored.id);
        // key per running instance, so two players of the same kind do not
        // overwrite each other
        const QString key = player.bus_name.isEmpty() ? stored.id : player.bus_name;
        last_media_[key] = {stored, stored_media};
        if (stats_) stats_->on_media(stored, stored_media);
        last_update_ms_[key] = QDateTime::currentMSecsSinceEpoch();
        pick_and_publish();
    }

    void on_news_loaded(const QVector<services::NewsService::NewsItem>& items,
                        int latest_id, int last_read_id, int last_popup_id) {
        if (items.isEmpty()) return;
        if (QGuiApplication::platformName() == "offscreen") return;   // headless tests
        // popup for the newest item the user has not seen (original behavior)
        for (const auto& item : items) {
            if (!item.popup || item.id <= last_popup_id) continue;
            QMessageBox box(nullptr);
            box.setWindowTitle(item.title);
            box.setText(item.content.left(600));
            box.setStandardButtons(QMessageBox::Ok);
            box.button(QMessageBox::Ok)->setText("Got it");
            box.exec();
            news_->mark_popup_shown(item.id);
            news_->mark_read(latest_id);
            return;   // one popup at a time
        }
        (void)last_read_id;
    }

    void on_player_gone(const QString& player_key) {
        last_media_.remove(player_key);
        last_update_ms_.remove(player_key);
        pick_and_publish();
    }

    // players.json arrived/changed or a player icon finished downloading:
    // refresh display names in the tray/settings and re-resolve branding.
    void on_players_database_changed() {
        if (players_db_ && players_db_->loaded()) {
            for (auto it = last_media_.begin(); it != last_media_.end(); ++it) {
                media::PlayerInfo& info = it.value().first;
                media::Media& media = it.value().second;
                if (const auto wk = players_db_->lookup(
                        info.service_id.isEmpty() ? info.id : info.service_id,
                        info.name, info.desktop_entry, media.url)) {
                    info.id = wk->id;
                    info.name = wk->name;
                    media.player_id = wk->id;
                    media.player_name = wk->name;
                    info.enabled = settings_->player_enabled(info.id);
                }
            }
        }
        save_players_menu();
        refresh_settings_window();
        pick_and_publish();
    }

    void apply_theme(ui::ThemeMode mode) {
        ui::theme::apply(app_, mode, settings_->accent_color());
        theme_mode_ = mode;
        accent_applied_ = settings_->accent_color();
    }

    bool control_player(const QString& method) {
        if (!observer_) return false;
        const media::PlayerInfo& p = last_published_.player;
        const QString ref = !p.bus_name.isEmpty() ? p.bus_name
            : (!p.service_id.isEmpty() ? p.service_id : p.id);
        if (ref.isEmpty()) return false;
        return observer_->send_player_command(ref, method);
    }

    void on_settings_changed() {
        const ui::ThemeMode mode = ui::theme_from_string(settings_->ui_theme());
        if (mode != theme_mode_ || accent_applied_ != settings_->accent_color())
            apply_theme(mode);
        // Keep the per-player branding of the currently published media; only
        // fall back to the configured default app id when no player is active.
        const QString target = last_published_.player.id.isEmpty()
            ? settings_->discord_application_id()
            : target_application_id(last_published_.player, last_published_.media.url);
        active_app_id_ = target;
        presence_->set_application_id(target);
        loon_->configure(cover_proxy_url(), settings_->custom_cover_proxy_auth(),
                         settings_->upload_local_covers());
        const QString sig = service_signature();
        if (amender_sig_ != sig) {
            amender_sig_ = sig;
            recreate_amender();
        }
        // metadata edits, filters, limits, paused behavior, ... apply live
        pick_and_publish();
        update_tray();
    }

    void check_paused_limit() {
        if (paused_since_ms_ <= 0 || paused_expired_) return;
        const int limit_min = settings_->show_paused_media_duration();
        if (limit_min <= 0) return;   // forever
        if (QDateTime::currentMSecsSinceEpoch() - paused_since_ms_
                > qint64(limit_min) * 60 * 1000) {
            paused_expired_ = true;
            clear_published(/*keep_pause_state=*/true);
        }
    }

private:
    static QString default_cover_proxy() {
        return QStringLiteral("wss://clients2.proxy.musicpresence.io/v0");
    }
    QString cover_proxy_url() const {
        const QString custom = settings_->custom_cover_proxy().trimmed();
        return custom.isEmpty() ? default_cover_proxy() : custom;
    }
    // Discord application id for a player: its well-known extra.discord_application_id
    // (so Discord shows "Listening to Riff" / "Listening to YouTube"), else
    // the configured default. `url` resolves browser tabs via web_domain.
    QString target_application_id(const media::PlayerInfo& player,
                                  const QString& url = QString()) const {
        if (players_db_ && players_db_->loaded()) {
            if (const auto wk = players_db_->lookup(player.id, player.name,
                                                    player.desktop_entry, url)) {
                if (!wk->discord_application_id.isEmpty())
                    return wk->discord_application_id;
            }
        }
        return settings_->discord_application_id();
    }
    QString service_signature() const {
        return QStringList{
            QString::number(settings_->preferred_album_cover_size()),
            QString::number(settings_->use_deezer_api()),
            QString::number(settings_->use_itunes_api()),
            QString::number(settings_->use_spotify_api()),
            settings_->spotify_client_id(), settings_->spotify_client_secret(),
            QString::number(settings_->use_tidal_api()),
            settings_->tidal_client_id(), settings_->tidal_client_secret(),
        }.join(u'\x1f');
    }

    // definitions::amenders::MusicApiAmender analog: tries the API matching
    // the player first (MusicApiAmenderOptions per-player behavior), then the
    // enabled generic chain, then uploads local covers through the loon proxy.
    class MusicApiAmender : public QObject {
    public:
        MusicApiAmender(QObject* parent, int cover_size)
            : QObject(parent), deezer_(cover_size), itunes_(cover_size ? cover_size : 200) {}
        ~MusicApiAmender() override {
            delete spotify_;
            delete tidal_;
        }
        void configure(api::LoonClient* loon, const settings::SettingsManager* s) {
            loon_ = loon;
            settings_ = s;
            delete spotify_;
            delete tidal_;
            spotify_ = nullptr;
            tidal_ = nullptr;
            if (s->use_spotify_api() && !s->spotify_client_id().isEmpty()
                && !s->spotify_client_secret().isEmpty()) {
                spotify_ = new api::music::SpotifyApi(
                    s->spotify_client_id(), s->spotify_client_secret(),
                    s->preferred_album_cover_size());
            }
            if (s->use_tidal_api() && !s->tidal_client_id().isEmpty()
                && !s->tidal_client_secret().isEmpty()) {
                tidal_ = new api::music::TidalApi(
                    s->tidal_client_id(), s->tidal_client_secret(),
                    s->preferred_album_cover_size());
            }
        }
        void clear_cache() { cache_.clear(); }
        void fetch(const media::Media& m,
                   std::function<void(std::optional<api::music::AlbumInfo>)> done) {
            const QString key = m.artist + u'\x1f' + m.album + u'\x1f' + m.title
                                + u'\x1f' + m.url;
            auto it = cache_.find(key);
            if (it != cache_.end()) {
                if (it->isEmpty()) done(std::nullopt); else done(*it);
                return;
            }
            // build the attempt order: player-matching service first, then the
            // user-enabled generic APIs (disabled services are never queried)
            std::vector<std::pair<QString, api::music::AbstractApi*>> chain;
            if (m.player_id.contains("spotify", Qt::CaseInsensitive) && spotify_)
                chain.push_back({"spotify", spotify_});
            if (m.player_id.contains("tidal", Qt::CaseInsensitive) && tidal_)
                chain.push_back({"tidal", tidal_});
            if (settings_ && settings_->use_deezer_api())
                chain.push_back({"deezer", &deezer_});
            if (settings_ && settings_->use_itunes_api())
                chain.push_back({"itunes", &itunes_});
            run_chain(chain, 0, m, key, std::move(done));
        }

    private:
        void run_chain(std::vector<std::pair<QString, api::music::AbstractApi*>> chain,
                       size_t index, const media::Media& m, const QString& key,
                       std::function<void(std::optional<api::music::AlbumInfo>)> done) {
            if (index >= chain.size()) { fall_back_to_local_cover(m, key, std::move(done)); return; }
            auto api = chain[index].second;
            api->fetch(m.artist, m.album, m.title,
                [this, chain = std::move(chain), index, m, key, done = std::move(done)]
                (std::optional<api::music::AlbumInfo> info) mutable {
                    if (info && !info->cover_url.isEmpty()) {
                        cache_.insert(key, *info);
                        done(info);
                        return;
                    }
                    run_chain(std::move(chain), index + 1, m, key, std::move(done));
                });
        }

        // definitions::amenders::ImageProxyAmender analog: upload local art
        void fall_back_to_local_cover(const media::Media& m, const QString& key,
                                      std::function<void(std::optional<api::music::AlbumInfo>)> done) {
            // YouTube (web media without album art): the video thumbnail is
            // the cover and the video link is the click target.
            if (const QString thumb = services::youtube_thumbnail_url(m.url); !thumb.isEmpty()) {
                api::music::AlbumInfo info;
                info.cover_url = thumb;
                info.album_url = m.url;
                info.source = "youtube";
                cache_.insert(key, info);
                done(info);
                return;
            }
            const QString art = m.art_url;
            if (art.startsWith("http://") || art.startsWith("https://")) {
                // Discord can load remote art directly
                api::music::AlbumInfo info;
                info.cover_url = art;
                info.source = "player";
                cache_.insert(key, info);
                done(info);
                return;
            }
            if (!settings_ || !settings_->upload_local_covers() || !loon_
                || !art.startsWith("file://")) {
                cache_.insert(key, api::music::AlbumInfo{});   // negative cache
                done(std::nullopt);
                return;
            }
            const QString local_path = QUrl(art).toLocalFile();
            QFile f(local_path);
            if (!f.open(QIODevice::ReadOnly)) {
                cache_.insert(key, api::music::AlbumInfo{});
                done(std::nullopt);
                return;
            }
            const QByteArray data = f.readAll();
            // content type by magic (players serve png/jpeg/webp)
            QString type = "image/png";
            if (data.startsWith("\xFF\xD8\xFF")) type = "image/jpeg";
            else if (data.startsWith("RIFF")) type = "image/webp";
            const QString ext = type == "image/jpeg" ? "jpg"
                              : type == "image/webp" ? "webp" : "png";
            const QString path = random_path(ext);
            loon_->upload(data, type, path, [this, key, done = std::move(done)](QString url) {
                if (url.isEmpty()) {
                    cache_.insert(key, api::music::AlbumInfo{});
                    done(std::nullopt);
                    return;
                }
                api::music::AlbumInfo info;
                info.cover_url = url;
                info.source = "proxy";
                cache_.insert(key, info);
                done(info);
            });
        }

        static QString random_path(const QString& ext) {
            QByteArray rand;
            rand.resize(8);
            for (int i = 0; i < 8; ++i) rand[i] = char(QRandomGenerator::global()->bounded(256));
            return QString::fromLatin1(rand.toHex()) + "." + ext;
        }

    public:
        api::music::DeezerApi deezer_;
        api::music::ITunesApi itunes_;
        api::music::SpotifyApi* spotify_ = nullptr;
        api::music::TidalApi* tidal_ = nullptr;
        api::LoonClient* loon_ = nullptr;
        const settings::SettingsManager* settings_ = nullptr;
        QHash<QString, api::music::AlbumInfo> cache_;
    };

    void recreate_amender() {
        amender_sig_ = service_signature();
        if (amender_) amender_->deleteLater();
        amender_ = new MusicApiAmender(this, settings_->preferred_album_cover_size());
        amender_->configure(loon_, settings_);
        pipeline_->set_amender([this](const media::Media& m,
                                      std::function<void(std::optional<api::music::AlbumInfo>)> done) {
            if (!settings_->get_album_covers()) { done(std::nullopt); return; }
            amender_->fetch(m, std::move(done));
        });
    }

    void clear_published(bool keep_pause_state = false) {
        presence_->clear();
        presence_has_content_ = false;
        last_published_ = pipeline::PipelineMedia{};
        if (!keep_pause_state) {
            paused_track_key_.clear();
            paused_since_ms_ = 0;
            paused_expired_ = false;
        }
        update_status_snapshot();
        update_tray();
        refresh_settings_window();
        if (settings_window_) settings_window_->update_preview(last_published_);
    }

    void on_consumed(const pipeline::PipelineMedia& pm) {
        const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
        const QString track_key = pm.player.id + u'\x1f' + pm.media.title + u'\x1f'
                                  + pm.media.artist + u'\x1f' + pm.media.album;
        if (pm.media.playing) {
            paused_track_key_.clear();
            paused_since_ms_ = 0;
            paused_expired_ = false;
        } else if (track_key != paused_track_key_) {
            paused_track_key_ = track_key;
            paused_since_ms_ = now_ms;
            paused_expired_ = false;
        }
        if (!settings_->discord_enabled()
            || (!pm.media.playing && !settings_->show_paused_media())
            || (!pm.media.playing && paused_expired_)) {
            if (last_published_.media.title != pm.media.title
                || last_published_.media.playing != pm.media.playing)
                qCInfo(logApp) << "presence suppressed for" << pm.media.title;
            // keep the paused-expired marker so re-emitted paused state stays hidden
            const bool keep = !pm.media.playing && paused_expired_;
            if (!last_published_.media.is_empty() || presence_has_content_) {
                clear_published(keep);
                presence_has_content_ = false;
            }
            return;
        }
        presence_has_content_ = true;
        // per-player Discord branding (original: extra.discord_application_id):
        // the player's own app id, plus its Discord small image badge and the
        // large-image fallback for tracks without cover art.
        const QString target = target_application_id(pm.player, pm.media.url);
        QString small_icon, large_fallback;
        if (players_db_ && players_db_->loaded()) {
            if (const auto wk = players_db_->lookup(pm.player.id, pm.player.name,
                                                    pm.player.desktop_entry, pm.media.url)) {
                small_icon = services::find_player_icon_url(*wk, u"discord-small-image"_s);
                large_fallback = services::find_player_icon_url(*wk, u"discord-large-image"_s);
            }
        }
        if (target != active_app_id_) {
            active_app_id_ = target;
            qCInfo(logApp) << "using player application id" << target << "for"
                           << (pm.player.name.isEmpty() ? pm.player.id : pm.player.name);
            presence_->set_application_id(target);   // deferred reconnect
        }
        presence_->update(pm.media, pm.album, small_icon, large_fallback);
        last_published_ = pm;
        update_status_snapshot();
        update_tray();
        refresh_settings_window();
        if (settings_window_) settings_window_->update_preview(pm);
        qCInfo(logApp) << "presence:" << pm.media.title << "/" << pm.media.artist
                       << "cover:" << (pm.album ? pm.album->cover_url : QString("(none)"))
                       << "playing:" << pm.media.playing;
    }

    void pick_and_publish() {
        // comparator: playing > paused, then most recently updated; sources are
        // filtered first (enabled player + preset filters) so a filtered item
        // never shadows a valid one
        const media::Media* best = nullptr;
        const media::PlayerInfo* best_player = nullptr;
        QString best_id;
        qint64 best_time = -1;
        for (auto it = last_media_.begin(); it != last_media_.end(); ++it) {
            media::PlayerInfo info = it.value().first;
            info.enabled = settings_->player_enabled(info.id);
            const media::Media& m = it.value().second;
            if (m.is_empty() || !info.enabled) continue;
            pipeline::PipelineMedia candidate{info, m, {}};
            if (!pipeline::passes_filters(candidate, *settings_)) continue;
            const qint64 t = last_update_ms_.value(it.key(), 0);
            const bool better = !best
                || (m.playing && !best->playing)
                || (m.playing == best->playing && t > best_time);
            if (better) {
                best = &m;
                best_player = &it.value().first;
                best_id = info.id;
                best_time = t;
            }
        }
        if (!best || !best_player) {
            if (!last_published_.media.is_empty()) clear_published();
            else { update_tray(); refresh_settings_window(); }
            return;
        }
        media::PlayerInfo info = *best_player;
        info.enabled = settings_->player_enabled(best_id);
        pipeline_->on_media_updated(info, *best);
    }

    void update_status_snapshot() {
        QJsonObject o;
        o["app"] = brand::kSlug;
        QJsonObject m;
        m["title"] = last_published_.media.title;
        m["artist"] = last_published_.media.artist;
        m["album"] = last_published_.media.album;
        m["player"] = last_published_.media.player_name;
        m["player_id"] = last_published_.media.player_id;
        m["playing"] = last_published_.media.playing;
        if (last_published_.album) {
            m["cover_url"] = last_published_.album->cover_url;
            m["cover_source"] = last_published_.album->source;
        }
        o["media"] = m;
        QMutexLocker lock(&status_mutex_);
        status_snapshot_ = o;
    }

    void update_tray() {
        if (!settings_->discord_enabled()) tray_->set_state(ui::TrayState::Off);
        else if (!last_published_.media.is_empty()) tray_->set_state(ui::TrayState::Active);
        else tray_->set_state(ui::TrayState::Idle);
        tray_->set_sharing(settings_->discord_enabled());
        const QString icon_path = (players_db_ && !last_published_.player.id.isEmpty())
            ? players_db_->menu_icon_path(last_published_.player.id) : QString();
        tray_->set_now_playing(last_published_.media.title, last_published_.media.artist,
                               icon_path);
        save_players_menu();
    }

    void refresh_settings_window() {
        if (settings_window_ && settings_window_->isVisible())
            settings_window_->update_players(last_media_);
    }

    void save_players_menu() {
        auto* menu = tray_->players_menu();
        menu->clear();
        QSet<QString> seen;
        for (auto it = last_media_.begin(); it != last_media_.end(); ++it) {
            const media::PlayerInfo& pi = it.value().first;
            if (seen.contains(pi.id)) continue;   // one entry per player id
            seen.insert(pi.id);
            const QString custom = settings_->player_display_name(pi.id);
            auto* action = menu->addAction(custom.isEmpty() ? pi.name : custom);
            if (players_db_) {
                const QString icon = players_db_->menu_icon_path(pi.id);
                if (!icon.isEmpty()) action->setIcon(QIcon(icon));
            }
            action->setCheckable(true);
            action->setChecked(settings_->player_enabled(pi.id));
            const QString pid = pi.id;
            connect(action, &QAction::toggled, this, [this, pid](bool on) {
                settings_->set_player_enabled(pid, on);
                settings_->save();
                pick_and_publish();
            });
        }
        if (last_media_.isEmpty())
            menu->addAction("No players detected")->setEnabled(false);
    }

    void open_settings() {
        if (!settings_window_) {
            settings_window_ = new SettingsWindow(*settings_);
            settings_window_->player_icon_path = [this](const QString& id) {
                return players_db_ ? players_db_->logo_path(id) : QString();
            };
            settings_window_->is_sharing = [this] { return settings_->discord_enabled(); };
            settings_window_->set_sharing = [this](bool on) {
                settings_->set_discord_enabled(on);
                settings_->save();
                if (!on) clear_published();
                update_tray();
            };
            settings_window_->player_control = [this](const QString& method) {
                control_player(method);
            };
            settings_window_->stats_provider = [this] { return stats_->snapshot(); };
            settings_window_->clear_stats = [this] { stats_->clear(); };
            settings_window_->discord_state = [this] {
                return qMakePair(presence_->connected(), presence_->username());
            };
            settings_window_->app_control_available = [this] { return observer_ != nullptr; };
            connect(settings_window_, &SettingsWindow::settings_changed,
                    this, &Application::on_settings_changed);
            connect(settings_window_, &SettingsWindow::language_changed,
                    this, [this](const QString& code) { i18n_.apply(code); });
            connect(settings_window_, &SettingsWindow::theme_changed,
                    this, [this](ui::theme::Theme t) { ui::theme::apply(app_, t); });
            connect(settings_window_, &SettingsWindow::update_check_requested,
                    this, [this] { news_->fetch_for_settings(); updates_->check(); });
            settings_window_->update_players(last_media_);
            settings_window_->update_preview(last_published_);
            settings_window_->update_discord_status(presence_->connected(), presence_->username());
            settings_window_->setAttribute(Qt::WA_DeleteOnClose);
        }
        settings_window_->show();
        settings_window_->raise();
        settings_window_->activateWindow();
    }

    ui::ThemeMode theme_mode_ = ui::ThemeMode::Dark;
    QApplication* app_ = nullptr;
    settings::SettingsManager* settings_ = nullptr;
    stats::StatsService* stats_ = nullptr;
    QString accent_applied_;
    media::SystemMediaObserver* observer_ = nullptr;
    pipeline::Pipeline* pipeline_ = nullptr;
    MusicApiAmender* amender_ = nullptr;
    presence::DiscordPresence* presence_ = nullptr;
    ui::Tray* tray_ = nullptr;
    QPointer<SettingsWindow> settings_window_;
    local_api::Server* local_api_ = nullptr;

    services::PlayersDatabase* players_db_ = nullptr;
    services::NewsService* news_ = nullptr;
    services::UpdateService* updates_ = nullptr;
    api::LoonClient* loon_ = nullptr;
    ui::TranslationService i18n_;
    QString active_app_id_;
    QTimer pause_timer_;
    QMap<QString, QPair<media::PlayerInfo, media::Media>> last_media_;
    QHash<QString, qint64> last_update_ms_;
    pipeline::PipelineMedia last_published_;
    QString amender_sig_;
    mutable QMutex status_mutex_;
    QJsonObject status_snapshot_;
    QString paused_track_key_;
    qint64 paused_since_ms_ = 0;
    bool paused_expired_ = false;
    bool presence_has_content_ = false;
};
