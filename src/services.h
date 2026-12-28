// Online services mirroring the original's data sources:
// - PlayersDatabase: live.musicpresence.app/v3/players.json (well-known players)
// - NewsService:     news.musicpresence.app/v1/static/news.min.json + NewsDialog
// - UpdateService:   GitHub releases check (informational only; the rebuild
//                    the auto-installer from ungive/update makes no sense here,
//                    since updating would replace this clone with the original)
#pragma once

#include "settings.h"

#include <QObject>
#include <QNetworkAccessManager>
#include <QUrl>
#include <QNetworkReply>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QCryptographicHash>
#include <QSet>
#include <QStringList>
#include <QUrlQuery>
#include <QRegularExpression>
#include <QLoggingCategory>
#include <QElapsedTimer>
#include <QDateTime>

Q_DECLARE_LOGGING_CATEGORY(logApp)
Q_DECLARE_LOGGING_CATEGORY(logNews)

using namespace Qt::Literals::StringLiterals;

namespace services {

// ---- PlayersDatabase (well-known players from music-presence/media-players) ----
// Source of truth: https://github.com/music-presence/media-players (MIT) and
// its public endpoint https://live.musicpresence.app/v3/players.json.
// v3 quirk (documented in the repo's scripts/3-players.py): identity match
// objects live under `experimental.lin_mpris_identity`, while `sources.lin_mpris`
// only holds plain service identifiers. Both shapes are parsed here.
class PlayersDatabase : public QObject {
    Q_OBJECT
public:
    struct Icon {
        QString label;   // "logo-128" | "tray-menu" | "discord-large-image" | ...
        QString type;    // "png" | "jpg" | "ico"
        QString url;
        QString md5;
    };
    struct WellKnownPlayer {
        struct Matcher {
            QString service;       // preprocessed MPRIS bus name suffix ("chromium", "Valent")
            QString identity;      // required Identity property ("" = any)
            QString desktop_entry; // required DesktopEntry property ("" = any)
        };
        QString id;         // "audacious"
        QString name;       // "Audacious"
        QString url;        // player website (repo field)
        QString discord_application_id;  // per-player presence branding (original: extra.*)
        QStringList mpris_ids;           // plain bus name identifiers ("audacious")
        QStringList domains;             // web_domain sources ("youtube.com", "music.youtube.com")
        QStringList smtc_ids;            // win_smtc / win_winrt app user model ids
        QStringList bundle_ids;          // mac_bundle / mac_mediaremote bundle identifiers
        QVector<Matcher> matchers;       // service + identity/desktop_entry matchers
        QVector<Icon> icons;

        // Returns true for an identity/desktop_entry-qualified match. A plain
        // identifier match sets *is_strong = false; per the media-players spec
        // a qualified matcher takes priority over a plain identifier.
        bool matches(const QString& mpris_id, const QString& identity,
                     const QString& desktop_entry, bool* is_strong = nullptr) const {
            for (const auto& m : matchers) {
                if (m.service != mpris_id) continue;
                if (!m.identity.isEmpty() && m.identity != identity) continue;
                if (!m.desktop_entry.isEmpty() && m.desktop_entry != desktop_entry) continue;
                if (is_strong) *is_strong = true;
                return true;
            }
            if (mpris_ids.contains(mpris_id) || id == mpris_id) {
                if (is_strong) *is_strong = false;
                return true;
            }
            return false;
        }
    };

    explicit PlayersDatabase(QObject* parent = nullptr) : QObject(parent) {
        load_cache();
        refresh();
    }

    static QVector<WellKnownPlayer> parse_json(const QByteArray& data) {
        QVector<WellKnownPlayer> players;
        const QJsonDocument doc = QJsonDocument::fromJson(data);
        if (!doc.isObject()) return players;
        const QJsonObject root = doc.object();
        const QJsonObject icons = root.value("icons").toObject();
        const QJsonArray arr = root.value("players").toArray();
        for (const auto& v : arr) {
            const QJsonObject p = v.toObject();
            WellKnownPlayer w;
            w.id = p.value("id").toString();
            w.name = p.value("name").toString();
            w.url = p.value("url").toString();
            w.discord_application_id =
                p.value("extra").toObject().value("discord_application_id").toString();
            if (w.id.isEmpty()) continue;
            auto read_matcher = [&](const QJsonValue& src) -> bool {
                WellKnownPlayer::Matcher m;
                if (src.isObject()) {
                    const QJsonObject o = src.toObject();
                    m.service = o.value("service").toString();
                    m.identity = o.value("identity").toString();
                    m.desktop_entry = o.value("desktop_entry").toString();
                    if (m.service.isEmpty()) return false;
                } else {
                    m.service = src.toString();
                    if (m.service.isEmpty()) return false;
                }
                w.matchers.append(m);
                return true;
            };
            // plain identifiers + (future/v4) inline matcher objects
            const QJsonArray lin = p.value("sources").toObject().value("lin_mpris").toArray();
            for (const auto& src : lin) {
                if (src.isObject()) read_matcher(src);
                else if (src.isString()) {
                    const QString s = src.toString();
                    if (!s.isEmpty()) w.mpris_ids.append(s);
                }
            }
            // v3: identity-qualified matchers live in experimental.lin_mpris_identity
            const QJsonArray ident =
                p.value("experimental").toObject().value("lin_mpris_identity").toArray();
            for (const auto& src : ident) read_matcher(src);
            // Windows SMTC and macOS bundle identifiers (both v3 and v4 keys)
            const QJsonObject sources = p.value("sources").toObject();
            for (const char* key : {"win_smtc", "win_winrt"}) {
                for (const auto& v : sources.value(QLatin1String(key)).toArray()) {
                    const QString id = v.toString();
                    if (!id.isEmpty()) w.smtc_ids.append(id);
                }
            }
            for (const char* key : {"mac_bundle", "mac_mediaremote"}) {
                for (const auto& v : sources.value(QLatin1String(key)).toArray()) {
                    const QString id = v.toString();
                    if (!id.isEmpty()) w.bundle_ids.append(id);
                }
            }
            // web player domains (matched against xesam:url for browser media)
            for (const auto& dv : p.value("sources").toObject().value("web_domain").toArray()) {
                const QString domain = dv.toString().trimmed().toLower();
                if (!domain.isEmpty()) w.domains.append(domain);
            }
            // icons (label/type/url/md5)
            for (const auto& iv : icons.value(w.id).toArray()) {
                const QJsonObject io = iv.toObject();
                PlayersDatabase::Icon icon;
                icon.label = io.value("label").toString();
                icon.type = io.value("type").toString();
                icon.url = io.value("url").toString();
                icon.md5 = io.value("md5").toString();
                if (!icon.label.isEmpty() && !icon.url.isEmpty())
                    w.icons.append(icon);
            }
            players.append(std::move(w));
        }
        add_builtins(players);
        return players;
    }

    // Host of a web player URL, lower case, without a leading "www.".
    static QString url_host(const QString& url) {
        if (url.isEmpty()) return {};
        QString host = QUrl(url.trimmed()).host().toLower();
        if (host.endsWith('.')) host.chop(1);
        if (host.startsWith(u"www."_s)) host.remove(0, 4);
        return host;
    }

    // Longest matching web_domain for a URL host ("music.youtube.com" wins
    // over "youtube.com"; youtu.be maps to the YouTube player).
    std::optional<WellKnownPlayer> lookup_url(const QString& url) const {
        const QString host = url_host(url);
        if (host.isEmpty()) return std::nullopt;
        const WellKnownPlayer* best = nullptr;
        int best_len = 0;
        for (const auto& p : players_) {
            for (const QString& d : p.domains) {
                if (host == d && d.size() > best_len) {
                    best = &p;
                    best_len = d.size();
                }
            }
        }
        if (!best) {
            // subdomains such as m.youtube.com fall back to the parent domain
            for (const auto& p : players_) {
                for (const QString& d : p.domains) {
                    if (host.endsWith('.' + d) && d.size() > best_len) {
                        best = &p;
                        best_len = d.size();
                    }
                }
            }
        }
        if (best) return *best;
        return std::nullopt;
    }

    // Windows SMTC app user model id (path basenames and ! suffix case are
    // normalized by comparing case-insensitively).
    std::optional<WellKnownPlayer> lookup_smtc(const QString& aumid) const {
        if (aumid.isEmpty()) return std::nullopt;
        auto basename = [](QString s) {
            const int i = s.lastIndexOf('\\');
            if (i >= 0) s = s.mid(i + 1);
            return s.toLower();
        };
        const QString full = aumid.toLower();
        const QString base = basename(aumid);
        for (const auto& p : players_) {
            for (const QString& id : p.smtc_ids) {
                if (id.compare(aumid, Qt::CaseInsensitive) == 0
                    || basename(id) == base)
                    return p;
            }
        }
        return std::nullopt;
    }

    // macOS media bundle identifier (com.spotify.client, com.apple.Music, ...).
    std::optional<WellKnownPlayer> lookup_bundle(const QString& bundle) const {
        if (bundle.isEmpty()) return std::nullopt;
        for (const auto& p : players_) {
            for (const QString& id : p.bundle_ids)
                if (id.compare(bundle, Qt::CaseInsensitive) == 0) return p;
        }
        return std::nullopt;
    }

    // Last resort for platforms without a stable identifier: display name or
    // normalized player id ("Apple Music" -> "apple-music").
    std::optional<WellKnownPlayer> lookup_name(const QString& name) const {
        if (name.isEmpty()) return std::nullopt;
        for (const auto& p : players_)
            if (p.name.compare(name, Qt::CaseInsensitive) == 0) return p;
        QString a = name.toLower();
        a.remove(QRegularExpression("[^a-z0-9]"));
        for (const auto& p : players_) {
            QString b = p.id.toLower();
            b.remove(QRegularExpression("[^a-z0-9]"));
            if (!a.isEmpty() && a == b) return p;
        }
        return std::nullopt;
    }

    // Match a player by the identifier the platform gives us. Linux: MPRIS
    // service id/identity plus xesam:url host; Windows: SMTC app user model
    // id; macOS: bundle identifier (or app name). Qualified MPRIS matchers
    // win over plain service identifiers; identifiers compare case-sensitively
    // (per the media-players spec) except platform ids.
    std::optional<WellKnownPlayer> lookup(const QString& mpris_id,
                                          const QString& identity,
                                          const QString& desktop_entry = QString(),
                                          const QString& url = QString()) const {
        std::optional<WellKnownPlayer> weak;
        for (const auto& p : players_) {
            bool strong = false;
            if (!p.matches(mpris_id, identity, desktop_entry, &strong)) continue;
            if (strong) return p;
            if (!weak) weak = p;
        }
        if (weak) return weak;
        if (auto u = lookup_url(url)) return u;
        if (auto s = lookup_smtc(mpris_id)) return s;
        if (auto b = lookup_bundle(mpris_id)) return b;
        return lookup_name(identity);
    }

    bool loaded() const { return !players_.isEmpty(); }

    const QVector<WellKnownPlayer>& players() const { return players_; }

    // ---- player icons (cached under <config>/icons/<id>/<label>.<type>) ----
    // Label preference for menus: tray-menu (ico) → logo-128 (png).
    QString icon_path(const QString& player_id, const QStringList& labels) {
        const auto it = icon_index_.constFind(player_id);
        if (it == icon_index_.constEnd()) return {};
        for (const QString& label : labels) {
            for (const auto& icon : it.value()) {
                if (icon.label != label) continue;
                const QString path = icon_cache_path(player_id, icon);
                if (QFile::exists(path)) return path;
                // fetch once, remember in-flight downloads
                if (!requested_icons_.contains(path)) {
                    requested_icons_.insert(path);
                    fetch_icon(player_id, icon, path);
                }
                return {};
            }
        }
        return {};
    }

    QString menu_icon_path(const QString& player_id) {
        return icon_path(player_id, {u"tray-menu"_s, u"logo-128"_s});
    }

    QString logo_path(const QString& player_id) {
        return icon_path(player_id, {u"logo-128"_s, u"tray-menu"_s});
    }

signals:
    void database_loaded();
    void icon_ready(const QString& player_id);

public slots:
    void refresh() {
        // refresh at most once per hour (original: minimum_cache_duration_seconds)
        if (last_fetch_.isValid() && last_fetch_.elapsed() < 3600 * 1000) return;
        // MUSICPRESENCE_PLAYERS_URL: override for tests; "off" disables fetching
        QString url_string = qEnvironmentVariable("MUSICPRESENCE_PLAYERS_URL");
        if (url_string == "off") return;
        if (url_string.isEmpty())
            url_string = QStringLiteral("https://live.musicpresence.app/v3/players.json");
        QUrl url(url_string);
        QNetworkRequest req(url);
        req.setTransferTimeout(10000);
        QNetworkReply* reply = nam_.get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                qCDebug(logApp) << "players.json fetch failed:" << reply->errorString();
                return;
            }
            const QByteArray data = reply->readAll();
            if (parse(data)) {
                last_fetch_.start();
                QFile f(cache_path());
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(data);
                qCInfo(logApp) << "players.json:" << players_.size() << "well-known players loaded";
                emit database_loaded();
            }
        });
    }

private:
    // entries the upstream database does not have yet (kept local until they
    // land in music-presence/media-players)
    static void add_builtins(QVector<WellKnownPlayer>& players) {
        for (const auto& p : players)
            if (p.id == u"riff"_s) return;   // upstream added it, nothing to do
        WellKnownPlayer riff;
        riff.id = u"riff"_s;
        riff.name = u"Riff"_s;
        riff.discord_application_id = u"1520100510877749358"_s;   // public MIT repo app id
        riff.matchers.append({u"chromium"_s, u"Riff"_s, QString()});
        players.append(riff);
    }

    bool parse(const QByteArray& data) {
        QVector<WellKnownPlayer> parsed = parse_json(data);
        if (parsed.isEmpty()) return false;
        players_ = std::move(parsed);
        icon_index_.clear();
        for (const auto& p : players_) icon_index_.insert(p.id, p.icons);
        return true;
    }

    void load_cache() {
        QFile f(cache_path());
        if (f.open(QIODevice::ReadOnly)) {
            if (parse(f.readAll()))
                qCInfo(logApp) << "players.json cache:" << players_.size() << "players";
        }
    }

    static QString cache_path() {
        return settings::config_dir() + "/players.json";
    }

    static QString icon_cache_path(const QString& id, const Icon& icon) {
        return settings::config_dir() + "/icons/" + id + "/" + icon.label + "." + icon.type;
    }

    void fetch_icon(const QString& player_id, const Icon& icon, const QString& path) {
        QNetworkRequest req{QUrl(icon.url)};
        req.setTransferTimeout(10000);
        QNetworkReply* reply = nam_.get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply, player_id, icon, path] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                qCDebug(logApp) << "player icon fetch failed:" << icon.url << reply->errorString();
                requested_icons_.remove(path);
                return;
            }
            const QByteArray data = reply->readAll();
            if (!icon.md5.isEmpty()
                && QString::fromLatin1(QCryptographicHash::hash(
                       data, QCryptographicHash::Md5).toHex()) != icon.md5) {
                qCDebug(logApp) << "player icon md5 mismatch:" << icon.url;
                requested_icons_.remove(path);
                return;
            }
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            if (!f.open(QIODevice::WriteOnly)) { requested_icons_.remove(path); return; }
            f.write(data);
            f.close();
            emit icon_ready(player_id);
        });
    }

    QNetworkAccessManager nam_;
    QVector<WellKnownPlayer> players_;
    QHash<QString, QVector<Icon>> icon_index_;
    QSet<QString> requested_icons_;
    QElapsedTimer last_fetch_;
};

// YouTube video id from a watch, youtu.be or shorts URL ("" when not YouTube).
inline QString youtube_video_id(const QString& url) {
    if (url.isEmpty()) return {};
    const QUrl u(url);
    const QString host = u.host().toLower();
    QString id;
    if (host == "youtu.be" || host.endsWith(".youtu.be")) {
        id = u.path().section('/', 1, 1);
    } else if (host == "youtube.com" || host.endsWith(".youtube.com")
               || host == "youtube-nocookie.com" || host.endsWith(".youtube-nocookie.com")) {
        id = QUrlQuery(u).queryItemValue("v");
        if (id.isEmpty()) {
            const QStringList parts = u.path().split('/', Qt::SkipEmptyParts);
            if (parts.size() >= 2 && (parts.at(0) == "shorts" || parts.at(0) == "embed"
                                      || parts.at(0) == "live"))
                id = parts.at(1);
        }
    }
    if (id.size() < 6) return {};
    static const QRegularExpression valid(u"^[A-Za-z0-9_-]{6,}$"_s);
    return valid.match(id).hasMatch() ? id : QString();
}

// Public thumbnail for a YouTube URL (used as cover when no album art exists).
inline QString youtube_thumbnail_url(const QString& url) {
    const QString id = youtube_video_id(url);
    if (id.isEmpty()) return {};
    return QStringLiteral("https://i.ytimg.com/vi/%1/hqdefault.jpg").arg(id);
}

// URL of a labelled icon (e.g. "discord-small-image") for a well-known player.
inline QString find_player_icon_url(const PlayersDatabase::WellKnownPlayer& player,
                                    const QString& label) {
    for (const auto& icon : player.icons)
        if (icon.label == label) return icon.url;
    return {};
}

// ---- NewsService (developer news + popups, like the original's NewsDialog) ----
class NewsService : public QObject {
    Q_OBJECT
public:
    struct NewsItem {
        int id = 0;
        bool popup = false;
        QString title;
        QString content;     // markdown-ish text
    };

    explicit NewsService(settings::SettingsManager* settings, QObject* parent = nullptr)
        : QObject(parent), s_(settings) {}

public slots:
    void refresh() {
        if (!s_->sub("general").value("show_news_popups").toBool(true)
            && !fetching_for_settings_) return;
        QUrl url(u"https://news.musicpresence.app/v1/static/news.min.json"_s);
        QNetworkReply* reply = nam_.get(QNetworkRequest(url));
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                fetching_for_settings_ = false;
                return;
            }
            const QJsonArray items = QJsonDocument::fromJson(reply->readAll())
                                         .object().value("news").toArray();
            QVector<NewsItem> news;
            int latest_id = 0;
            for (const auto& v : items) {
                const QJsonObject o = v.toObject();
                const QJsonObject meta = o.value("meta").toObject();
                if (!meta.value("published").toBool()) continue;
                NewsItem item;
                item.id = o.value("id").toInt();
                item.popup = meta.value("popup").toBool();
                item.title = o.value("title").toObject().value("en").toString();
                item.content = o.value("content").toObject().value("en").toString();
                if (item.id > latest_id) latest_id = item.id;
                news.append(item);
            }
            fetching_for_settings_ = false;
            const int last_read = s_->sub("general").value("last_read_news_id_in_settings").toInt(0);
            const int last_popup = s_->sub("general").value("last_shown_news_popup_id").toInt(0);
            emit news_loaded(news, latest_id, last_read, last_popup);
        });
    }

    void fetch_for_settings() {
        fetching_for_settings_ = true;
        refresh();
    }

    void mark_popup_shown(int id) {
        QJsonObject o = s_->sub("general");
        o["last_shown_news_popup_id"] = id;
        s_->set_sub("general", o);
        s_->save();
    }
    void mark_read(int id) {
        QJsonObject o = s_->sub("general");
        o["last_read_news_id_in_settings"] = id;
        s_->set_sub("general", o);
        s_->save();
    }

signals:
    void news_loaded(const QVector<services::NewsService::NewsItem>& items,
                     int latest_id, int last_read_id, int last_popup_id);

private:
    settings::SettingsManager* s_;
    QNetworkAccessManager nam_;
    bool fetching_for_settings_ = false;
};

// True when `latest` (for example "v0.9.0") is a newer semantic version than
// `current` ("0.8.1"). Leading v and pre-release/build suffixes are ignored.
inline bool version_is_newer(const QString& latest, const QString& current) {
    auto parse = [](QString v) {
        v = v.trimmed();
        if (v.startsWith('v') || v.startsWith('V')) v.remove(0, 1);
        v = v.section('-', 0, 0).section('+', 0, 0);
        QVector<int> parts;
        for (const QString& p : v.split('.')) {
            bool ok = false;
            const int n = p.toInt(&ok);
            parts.append(ok ? n : 0);
        }
        return parts;
    };
    const QVector<int> a = parse(latest);
    const QVector<int> b = parse(current);
    if (latest.trimmed().isEmpty()) return false;
    const int n = qMax(a.size(), b.size());
    for (int i = 0; i < n; ++i) {
        const int x = i < a.size() ? a.at(i) : 0;
        const int y = i < b.size() ? b.at(i) : 0;
        if (x != y) return x > y;
    }
    return false;
}

// ---- UpdateService: checks GitHub for a newer Nowcast release ----
class UpdateService : public QObject {
    Q_OBJECT
public:
    explicit UpdateService(QObject* parent = nullptr) : QObject(parent) {}

    bool busy() const { return busy_; }

public slots:
    void check() {
        if (busy_) return;
        busy_ = true;
        emit check_started();
        QUrl url(u"https://api.github.com/repos/blazebsc/nowcast/releases/latest"_s);
        QNetworkRequest req(url);
        req.setTransferTimeout(10000);
        req.setHeader(QNetworkRequest::UserAgentHeader,
                      QByteArray("Nowcast/") + brand::version().toUtf8());
        req.setRawHeader("Accept", "application/vnd.github+json");
        QNetworkReply* reply = nam_.get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            reply->deleteLater();
            busy_ = false;
            if (reply->error() != QNetworkReply::NoError) {
                emit check_failed(reply->errorString());
                return;
            }
            const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
            const QString tag = o.value("tag_name").toString();
            if (tag.isEmpty()) {
                emit check_failed(QStringLiteral("The release feed returned no version."));
                return;
            }
            emit check_finished(tag, o.value("name").toString(),
                                o.value("html_url").toString(),
                                o.value("body").toString());
        });
    }

signals:
    void check_started();
    void check_finished(const QString& tag, const QString& name, const QString& url,
                        const QString& body);
    void check_failed(const QString& error);

private:
    QNetworkAccessManager nam_;
    bool busy_ = false;
};

} // namespace services
