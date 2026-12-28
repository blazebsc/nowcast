// settings::SettingsManager — JSON settings with the original's key names.
// Structure mirrors SettingsManager<SettingsConfigVersion<1>> as recovered
// from the binary (discord_settings, discord_appearance, media_detection,
// player_settings, metadata_edits, services, advanced).
#pragma once

#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QFile>
#include <QDir>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QLoggingCategory>
#include <QUrl>
#include <QDateTime>
#include "brand.h"

Q_DECLARE_LOGGING_CATEGORY(logApp)

namespace settings {

inline QString config_dir() {
    // deterministic (works before QApplication exists). The env override keeps
    // tests and portable runs out of the user's real config directory.
    QString dir = qEnvironmentVariable("NOWCAST_CONFIG_DIR");
    if (dir.isEmpty()) dir = qEnvironmentVariable("MUSICPRESENCE_CONFIG_DIR");
    if (dir.isEmpty()) {
        dir = QDir::homePath() + "/.config/" + brand::kConfigDirName;
        // one-time migration from the pre-rename directory
        const QString legacy = QDir::homePath() + "/.config/musicpresence-rebuild";
        if (!QDir(dir).exists() && QDir(legacy).exists()) {
            QDir().mkpath(dir);
            for (const char* f : {"settings.json", "players.json", "stats.json"}) {
                if (QFile::exists(legacy + "/" + f))
                    QFile::copy(legacy + "/" + f, dir + "/" + f);
            }
        }
    }
    QDir().mkpath(dir);
    return dir;
}

inline QString config_path() { return config_dir() + "/settings.json"; }

class SettingsManager {
public:
    SettingsManager() { load(); }

    void load() {
        QFile f(config_path());
        if (f.open(QIODevice::ReadOnly)) {
            root = QJsonDocument::fromJson(f.readAll()).object();
            // migrate flat keys from the 0.1 layout
            if (root.contains("discord_appearance") && root.contains("services") == false) {
                QJsonObject app = root.value("discord_appearance").toObject();
                QJsonObject services;
                services["get_album_covers"] = app.value("show_album_cover").toBool(true);
                services["preferred_album_cover_size"] = app.value("preferred_album_cover_size").toInt(200);
                root["services"] = services;
            }
            migrate_edit_settings();
        }
    }

    bool save() const {
        // Atomic replace in the same directory. QFile::remove() must not be
        // short-circuited: on a fresh profile the file does not exist yet and
        // its false return used to abort the rename (settings were never saved).
        QTemporaryFile tmp(config_path() + ".tmpXXXXXX");
        if (!tmp.open()) return false;
        tmp.write(QJsonDocument(root).toJson());
        if (!tmp.flush()) return false;
        tmp.close();
        QFile::remove(config_path());
        return QFile::rename(tmp.fileName(), config_path());
    }

    QJsonObject sub(const QString& key) const { return root.value(key).toObject(); }
    void set_sub(const QString& key, const QJsonObject& value) { root[key] = value; }

    // ---- general ----
    bool open_settings_when_launched_again() const {
        return sub("general").value("open_settings_when_launched_again").toBool(true);
    }
    void set_open_settings_when_launched_again(bool v) {
        QJsonObject o = sub("general"); o["open_settings_when_launched_again"] = v; set_sub("general", o);
    }
    bool remember_last_opened_settings_panel() const {
        return sub("general").value("remember_last_opened_settings_panel").toBool(true);
    }
    QString last_opened_settings_panel() const {
        return sub("general").value("last_opened_settings_panel").toString();
    }
    void set_last_opened_settings_panel(const QString& id) {
        QJsonObject o = sub("general"); o["last_opened_settings_panel"] = id; set_sub("general", o);
    }

    // ---- discord_settings ----
    bool discord_enabled() const { return sub("discord_settings").value("enabled").toBool(true); }
    void set_discord_enabled(bool v) {
        QJsonObject o = sub("discord_settings"); o["enabled"] = v; set_sub("discord_settings", o);
    }
    QString discord_application_id() const {
        QString custom = sub("discord_settings").value("custom_discord_application_id").toString();
        return custom.isEmpty() ? QStringLiteral("1246943204411179120") : custom;
    }
    void set_custom_discord_application_id(const QString& id) {
        QJsonObject o = sub("discord_settings");
        o["custom_discord_application_id"] = id;
        set_sub("discord_settings", o);
    }
    bool use_listening_activity_type() const {
        return sub("discord_settings").value("use_listening_activity_type").toBool(true);
    }
    void set_use_listening_activity_type(bool v) {
        QJsonObject o = sub("discord_settings"); o["use_listening_activity_type"] = v; set_sub("discord_settings", o);
    }

    // profile display: what follows "Listening to …"
    // artist | title | player_name | media_type
    QString profile_display_type() const {
        return sub("discord_settings").value("profile_display_type").toString("artist");
    }
    void set_profile_display_type(const QString& v) {
        QJsonObject o = sub("discord_settings"); o["profile_display_type"] = v; set_sub("discord_settings", o);
    }

    // ---- text layout (original: artist_line / title_line / album prefixes) ----
    QString artist_prefix() const {
        return sub("discord_settings").value("artist_prefix").toString("by");
    }
    void set_artist_prefix(const QString& v) {
        QJsonObject o = sub("discord_settings"); o["artist_prefix"] = v; set_sub("discord_settings", o);
    }
    bool single_line_title_artist() const {
        return sub("discord_settings").value("single_line_title_artist").toBool(false);
    }
    void set_single_line_title_artist(bool v) {
        QJsonObject o = sub("discord_settings"); o["single_line_title_artist"] = v; set_sub("discord_settings", o);
    }
    QString album_prefix() const {
        return sub("discord_settings").value("album_prefix").toString("on");
    }
    void set_album_prefix(const QString& v) {
        QJsonObject o = sub("discord_settings"); o["album_prefix"] = v; set_sub("discord_settings", o);
    }
    // label line shown under the status (assets.large_text): "player" | "album" | "off"
    QString image_text_type() const {
        return sub("discord_settings").value("image_text_type").toString("player");
    }
    void set_image_text_type(const QString& v) {
        QJsonObject o = sub("discord_settings"); o["image_text_type"] = v; set_sub("discord_settings", o);
    }

    // ---- buttons ----
    bool show_song_link_button() const {
        return sub("discord_settings").value("show_song_link_button").toBool(false);
    }
    void set_show_song_link_button(bool v) {
        QJsonObject o = sub("discord_settings"); o["show_song_link_button"] = v; set_sub("discord_settings", o);
    }
    QString custom_button_text() const {
        return sub("discord_settings").value("custom_button_text").toString();
    }
    QString custom_button_url() const {
        return sub("discord_settings").value("custom_button_url").toString();
    }
    void set_custom_button(const QString& text, const QString& url) {
        QJsonObject o = sub("discord_settings");
        o["custom_button_text"] = text; o["custom_button_url"] = url;
        set_sub("discord_settings", o);
    }

    // ---- paused media (discord_appearance) ----
    bool show_paused_media() const {
        return sub("discord_appearance").value("show_paused_media").toBool(true);
    }
    void set_show_paused_media(bool v) {
        QJsonObject o = sub("discord_appearance"); o["show_paused_media"] = v; set_sub("discord_appearance", o);
    }
    int show_paused_media_duration() const {   // minutes, 0 = forever
        return sub("discord_appearance").value("show_paused_media_duration").toInt(0);
    }
    void set_show_paused_media_duration(int minutes) {
        QJsonObject o = sub("discord_appearance"); o["show_paused_media_duration"] = minutes; set_sub("discord_appearance", o);
    }
    bool freeze_paused_progress() const {
        return sub("discord_appearance").value("freeze_paused_progress").toBool(true);
    }
    void set_freeze_paused_progress(bool v) {
        QJsonObject o = sub("discord_appearance"); o["freeze_paused_progress"] = v; set_sub("discord_appearance", o);
    }

    // ---- appearance (theme; original: "App theme" System/Light/Dark) ----
    QString ui_theme() const {   // "system" | "light" | "dark"
        return sub("appearance").value("ui_theme").toString("system");
    }
    void set_ui_theme(const QString& v) {
        QJsonObject o = sub("appearance"); o["ui_theme"] = v; set_sub("appearance", o);
    }
    QString accent_color() const {
        const QString c = sub("appearance").value("accent_color").toString();
        return c.isEmpty() ? QStringLiteral("#9EDAFE") : c;
    }
    void set_accent_color(const QString& hex) {
        QJsonObject o = sub("appearance"); o["accent_color"] = hex; set_sub("appearance", o);
    }
    bool show_cover_in_status() const {
        return sub("appearance").value("show_cover").toBool(true);
    }
    void set_show_cover_in_status(bool v) {
        QJsonObject o = sub("appearance"); o["show_cover"] = v; set_sub("appearance", o);
    }

    // ---- services (music APIs) ----
    bool get_album_covers() const { return sub("services").value("get_album_covers").toBool(true); }
    void set_get_album_covers(bool v) {
        QJsonObject o = sub("services"); o["get_album_covers"] = v; set_sub("services", o);
    }
    int preferred_album_cover_size() const {
        return sub("services").value("preferred_album_cover_size").toInt(200);
    }
    void set_preferred_album_cover_size(int v) {
        QJsonObject o = sub("services"); o["preferred_album_cover_size"] = v; set_sub("services", o);
    }
    bool use_deezer_api() const { return sub("services").value("use_deezer_api").toBool(true); }
    bool use_itunes_api() const { return sub("services").value("use_itunes_api").toBool(true); }
    void set_use_deezer_api(bool v) {
        QJsonObject o = sub("services"); o["use_deezer_api"] = v; set_sub("services", o);
    }
    void set_use_itunes_api(bool v) {
        QJsonObject o = sub("services"); o["use_itunes_api"] = v; set_sub("services", o);
    }

    // ---- media detection / players ----
    bool disable_all_players_by_default() const {
        return sub("media_detection").value("disable_all_players_by_default").toBool(false);
    }
    bool player_enabled(const QString& id) const {
        return sub("player_settings").value(id).toObject().value("enabled")
            .toBool(!disable_all_players_by_default());
    }
    void set_player_enabled(const QString& id, bool enabled) {
        QJsonObject ps = sub("player_settings");
        QJsonObject e = ps.value(id).toObject();
        e["enabled"] = enabled;
        ps[id] = e;
        set_sub("player_settings", ps);
    }
    QString player_display_name(const QString& id) const {
        return sub("player_settings").value(id).toObject().value("display_name").toString();
    }
    void set_player_display_name(const QString& id, const QString& name) {
        QJsonObject ps = sub("player_settings");
        QJsonObject e = ps.value(id).toObject();
        e["display_name"] = name;
        ps[id] = e;
        set_sub("player_settings", ps);
    }

    // ---- metadata edits ----
    // The original stores the presets as denylist/allowlist id arrays:
    //   disabled_edits        — default-on edits (filters, repairs, recommended) the user turned off
    //   enabled_optional_edits — default-off edits (optional replacements) the user turned on
    bool edit_enabled(const QString& id, bool default_enabled) const {
        const QJsonObject me = sub("metadata_edits");
        if (default_enabled)
            return !string_array(me.value("disabled_edits")).contains(id);
        return string_array(me.value("enabled_optional_edits")).contains(id);
    }
    void set_edit_enabled(const QString& id, bool enabled, bool default_enabled) {
        QJsonObject me = sub("metadata_edits");
        const char* key = default_enabled ? "disabled_edits" : "enabled_optional_edits";
        QStringList ids = string_array(me.value(key));
        const bool listed = ids.contains(id);
        const bool should_list = default_enabled ? !enabled : enabled;
        if (should_list && !listed) ids.append(id);
        if (!should_list && listed) ids.removeAll(id);
        QJsonArray arr;
        for (const QString& s : ids) arr.append(s);
        me[key] = arr;
        set_sub("metadata_edits", me);
    }
    // legacy 0.3 object-shaped keys (migrated in load())
    bool filter_enabled(const QString& id) const { return edit_enabled(id, true); }
    void set_filter_enabled(const QString& id, bool on) { set_edit_enabled(id, on, true); }
    bool optional_edit_enabled(const QString& id) const { return edit_enabled(id, false); }
    void set_optional_edit_enabled(const QString& id, bool on) { set_edit_enabled(id, on, false); }

    // ---- music API credentials (original: spotify_api_credentials /
    // tidal_api_credentials; the original also requires users to enter their
    // own credentials since 2.3.6) ----
    QString spotify_client_id() const {
        return sub("spotify_api_credentials").value("client_id").toString();
    }
    QString spotify_client_secret() const {
        return sub("spotify_api_credentials").value("client_secret").toString();
    }
    void set_spotify_api_credentials(const QString& id, const QString& secret) {
        QJsonObject o;
        o["client_id"] = id; o["client_secret"] = secret;
        set_sub("spotify_api_credentials", o);
    }
    QString tidal_client_id() const {
        return sub("tidal_api_credentials").value("client_id").toString();
    }
    QString tidal_client_secret() const {
        return sub("tidal_api_credentials").value("client_secret").toString();
    }
    void set_tidal_api_credentials(const QString& id, const QString& secret) {
        QJsonObject o;
        o["client_id"] = id; o["client_secret"] = secret;
        set_sub("tidal_api_credentials", o);
    }
    bool use_spotify_api() const { return sub("services").value("use_spotify_api").toBool(false); }
    bool use_tidal_api() const { return sub("services").value("use_tidal_api").toBool(false); }
    void set_use_spotify_api(bool v) {
        QJsonObject o = sub("services"); o["use_spotify_api"] = v; set_sub("services", o);
    }
    void set_use_tidal_api(bool v) {
        QJsonObject o = sub("services"); o["use_tidal_api"] = v; set_sub("services", o);
    }

    // ---- loon cover proxy (original: "Upload cover images from media players",
    // "Custom cover proxy server") ----
    bool upload_local_covers() const {
        return sub("services").value("upload_local_covers").toBool(true);
    }
    void set_upload_local_covers(bool v) {
        QJsonObject o = sub("services"); o["upload_local_covers"] = v; set_sub("services", o);
    }
    QString custom_cover_proxy() const {
        return sub("services").value("custom_cover_proxy").toString();
    }
    void set_custom_cover_proxy(const QString& v) {
        QJsonObject o = sub("services"); o["custom_cover_proxy"] = v; set_sub("services", o);
    }
    QString custom_cover_proxy_auth() const {
        return sub("services").value("custom_cover_proxy_auth").toString();
    }
    void set_custom_cover_proxy_auth(const QString& v) {
        QJsonObject o = sub("services"); o["custom_cover_proxy_auth"] = v; set_sub("services", o);
    }

    // ---- theme (original: App theme / System theme / Light / Dark) ----
    QString app_theme() const {
        return sub("general").value("app_theme").toString("system");
    }
    void set_app_theme(const QString& v) {
        QJsonObject o = sub("general"); o["app_theme"] = v; set_sub("general", o);
    }

    // ---- language ----
    QString language() const {
        return sub("general").value("language").toString("system");
    }
    void set_language(const QString& v) {
        QJsonObject o = sub("general"); o["language"] = v; set_sub("general", o);
    }
    bool show_news_popups() const {
        return sub("general").value("show_news_popups").toBool(true);
    }
    void set_show_news_popups(bool v) {
        QJsonObject o = sub("general"); o["show_news_popups"] = v; set_sub("general", o);
    }

    // ---- custom metadata edits (original: ungive::media::edits::* via the
    // MetadataEdits panels; stored per rule like AttributeReplacement) ----
    QJsonArray custom_edits() const {
        return sub("metadata_edits").value("custom_edits").toArray();
    }
    void set_custom_edits(const QJsonArray& rules) {
        QJsonObject me = sub("metadata_edits");
        me["custom_edits"] = rules;
        set_sub("metadata_edits", me);
    }

    // ---- advanced ----
    int presence_update_limiter_time_frame() const {
        return sub("advanced").value("presence_update_limiter_time_frame").toInt(5000);
    }
    void set_presence_update_limiter_time_frame(int ms) {
        QJsonObject o = sub("advanced"); o["presence_update_limiter_time_frame"] = ms; set_sub("advanced", o);
    }
    // at most `count` presence updates per `time_frame` ms (original keys)
    int presence_update_limiter_count() const {
        return sub("advanced").value("presence_update_limiter_count").toInt(5);
    }
    void set_presence_update_limiter_count(int n) {
        QJsonObject o = sub("advanced"); o["presence_update_limiter_count"] = n; set_sub("advanced", o);
    }
    bool local_api_enabled() const {
        return sub("advanced").value("local_api_enabled").toBool(true);
    }
    void set_local_api_enabled(bool v) {
        QJsonObject o = sub("advanced"); o["local_api_enabled"] = v; set_sub("advanced", o);
    }

    QJsonObject root;

private:
    static QStringList string_array(const QJsonValue& v) {
        QStringList out;
        if (v.isArray()) {
            for (const auto& item : v.toArray()) out.append(item.toString());
        } else if (v.isObject()) {
            // legacy shape: {id: true} — true entries were enabled
            const QJsonObject o = v.toObject();
            for (auto it = o.begin(); it != o.end(); ++it)
                if (it.value().toBool()) out.append(it.key());
        }
        return out;
    }

    // 0.3 stored `enabled_filters` / `enabled_optional_edits` as {id: bool}
    // objects. Fold those into the original's id arrays once.
    void migrate_edit_settings() {
        QJsonObject me = sub("metadata_edits");
        if (!me.contains("enabled_filters") && !me.value("enabled_optional_edits").isObject())
            return;
        if (me.value("enabled_filters").isObject()) {
            const QJsonObject f = me.value("enabled_filters").toObject();
            QStringList disabled = string_array(me.value("disabled_edits"));
            for (auto it = f.begin(); it != f.end(); ++it) {
                if (!it.value().toBool(true) && !disabled.contains(it.key()))
                    disabled.append(it.key());
            }
            QJsonArray arr;
            for (const QString& id : disabled) arr.append(id);
            me["disabled_edits"] = arr;
            me.remove("enabled_filters");
        }
        if (me.value("enabled_optional_edits").isObject()) {
            const QJsonObject f = me.value("enabled_optional_edits").toObject();
            QJsonArray arr;
            for (auto it = f.begin(); it != f.end(); ++it)
                if (it.value().toBool(false)) arr.append(it.key());
            me["enabled_optional_edits"] = arr;
        }
        set_sub("metadata_edits", me);
    }
};

} // namespace settings
