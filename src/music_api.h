// api::music — cover art / album links from the same public APIs the original
// uses (recovered classes: api::music::AbstractApi, AbstractHttpJsonApi,
// DeezerApi, ITunesApi, SpotifyApi, TidalApi, MemoizedApi;
// api::oauth2::OAuth2Api feeding SpotifyAuthApi/TidalAuthApi).
//
// v1 deviations: callback-based fetches with per-request state instead of a
// shared result signal; Spotify/TIDAL use the user's own credentials
// (client-credentials flow), like the original since 2.3.6.
#pragma once

#include <QObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QUrlQuery>
#include <QHash>
#include <QLoggingCategory>
#include <functional>
#include <optional>
#include <memory>

using namespace Qt::Literals::StringLiterals;

Q_DECLARE_LOGGING_CATEGORY(logApi)

namespace api {
namespace music {

struct AlbumInfo {
    QString cover_url;
    QString album_url;   // web page for the album (button link)
    QString source;      // "deezer" / "itunes" / "spotify" / "tidal" / "player" / "proxy"
    bool isEmpty() const { return cover_url.isEmpty(); }
};

using FetchCallback = std::function<void(std::optional<AlbumInfo>)>;

// api::music::AbstractApi (callback flavor)
class AbstractApi {
public:
    virtual ~AbstractApi() = default;
    virtual void fetch(const QString& artist, const QString& album,
                       const QString& title, FetchCallback done) = 0;
};

} // namespace music

// api::oauth2::OAuth2Api — client-credentials token management
// (feeds the original's SpotifyAuthApi / TidalAuthApi)
namespace oauth2 {

class OAuth2Api : public QObject {
    Q_OBJECT
public:
    OAuth2Api(const QString& token_url, const QString& client_id,
              const QString& client_secret, QObject* parent = nullptr)
        : QObject(parent), token_url_(token_url), client_id_(client_id),
          client_secret_(client_secret) {}

    QNetworkAccessManager nam_;

    void set_credentials(const QString& id, const QString& secret) {
        if (id == client_id_ && secret == client_secret_) return;
        client_id_ = id;
        client_secret_ = secret;
        token_.clear();   // force re-auth
    }

    void token(std::function<void(std::optional<QString>)> done) {
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        if (!token_.isEmpty() && now < token_expires_at_ - 60) {
            done(token_);
            return;
        }
        if (client_id_.isEmpty() || client_secret_.isEmpty()) {
            done(std::nullopt);
            return;
        }
        // coalesce concurrent callers into one token request
        waiters_.append(std::move(done));
        if (refreshing_) return;
        refreshing_ = true;
        QNetworkRequest req{QUrl(token_url_)};
        req.setTransferTimeout(8000);
        const QString basic = "Basic " +
            QString::fromLatin1(QByteArray(client_id_.toUtf8() + ":" + client_secret_.toUtf8())
                                    .toBase64());
        req.setRawHeader("Authorization", basic.toUtf8());
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
        QUrlQuery body;
        body.addQueryItem("grant_type", "client_credentials");
        QNetworkReply* reply = nam_.post(req, body.toString(QUrl::FullyEncoded).toUtf8());
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            reply->deleteLater();
            refreshing_ = false;
            const auto waiters = std::move(waiters_);
            waiters_.clear();
            std::optional<QString> result;
            if (reply->error() != QNetworkReply::NoError) {
                qCDebug(logApi) << "OAuth2 token failed:" << reply->errorString();
                token_.clear();
            } else {
                const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
                token_ = o.value("access_token").toString();
                token_expires_at_ = QDateTime::currentSecsSinceEpoch()
                                    + qint64(o.value("expires_in").toInt(3600));
                if (!token_.isEmpty()) result = token_;
            }
            for (const auto& w : waiters)
                if (w) w(result);
        });
    }

private:
    QString token_url_;
    QString client_id_, client_secret_;
    QString token_;
    qint64 token_expires_at_ = 0;
    bool refreshing_ = false;
    QVector<std::function<void(std::optional<QString>)>> waiters_;
};

} // namespace oauth2

namespace music {

// api::music::SpotifyApi — requires the user's own credentials
// (the original disabled this by default in 2.3.6 for the same reason)
class SpotifyApi : public AbstractApi {
public:
    SpotifyApi(const QString& client_id, const QString& client_secret, int cover_size = 300)
        : oauth_(new api::oauth2::OAuth2Api(
              u"https://accounts.spotify.com/api/token"_s, client_id, client_secret)),
          cover_size_(cover_size) {}
    ~SpotifyApi() override { delete oauth_; }

    void fetch(const QString& artist, const QString& album,
               const QString& title, FetchCallback done) override {
        api::oauth2::OAuth2Api* oauth = oauth_;
        const int size = cover_size_;
        oauth->token([oauth, artist, album, title, size, done = std::move(done)]
                     (std::optional<QString> token) {
            if (!token || artist.isEmpty()) { done(std::nullopt); return; }
            const QString query = !album.isEmpty() ? artist + " " + album
                                                   : artist + " " + title;
            QUrl url(u"https://api.spotify.com/v1/search"_s);
            QUrlQuery q;
            q.addQueryItem("q", query);
            q.addQueryItem("type", "album");
            q.addQueryItem("limit", "1");
            url.setQuery(q);
            QNetworkRequest req(url);
            req.setTransferTimeout(8000);
            req.setRawHeader("Authorization", "Bearer " + token->toUtf8());
            QNetworkReply* reply = oauth->nam_.get(req);
            QObject::connect(reply, &QNetworkReply::finished, oauth,
                             [reply, size, done = std::move(done)] {
                reply->deleteLater();
                if (reply->error() != QNetworkReply::NoError) { done(std::nullopt); return; }
                const QJsonArray items = QJsonDocument::fromJson(reply->readAll())
                    .object().value("albums").toObject().value("items").toArray();
                if (items.isEmpty()) { done(std::nullopt); return; }
                const QJsonObject a = items.at(0).toObject();
                AlbumInfo info;
                info.source = "spotify";
                info.album_url = a.value("external_urls").toObject().value("spotify").toString();
                // images: sorted big→small (640/300/64); pick nearest to preferred size
                const QJsonArray images = a.value("images").toArray();
                int best_w = -1;
                QString best_url;
                for (const auto& img : images) {
                    const QJsonObject im = img.toObject();
                    const int w = im.value("width").toInt();
                    if (w <= size * 2 && w > best_w) {
                        best_w = w;
                        best_url = im.value("url").toString();
                    }
                }
                if (best_url.isEmpty() && !images.isEmpty())
                    best_url = images.last().toObject().value("url").toString();
                info.cover_url = best_url;
                done(info.cover_url.isEmpty() ? std::nullopt : std::optional(info));
            });
        });
    }

    api::oauth2::OAuth2Api* oauth() { return oauth_; }

private:
    api::oauth2::OAuth2Api* oauth_;
    int cover_size_;
};

// api::music::TidalApi — user's own credentials; OpenAPI v2 search
class TidalApi : public AbstractApi {
public:
    TidalApi(const QString& client_id, const QString& client_secret, int cover_size = 640)
        : oauth_(new api::oauth2::OAuth2Api(
              u"https://auth.tidal.com/v1/oauth2/token"_s, client_id, client_secret)),
          cover_size_(cover_size) {}
    ~TidalApi() override { delete oauth_; }

    void fetch(const QString& artist, const QString& album,
               const QString& title, FetchCallback done) override {
        api::oauth2::OAuth2Api* oauth = oauth_;
        const int size = cover_size_;
        oauth->token([oauth, artist, album, title, size, done = std::move(done)]
                     (std::optional<QString> token) {
            if (!token || artist.isEmpty()) { done(std::nullopt); return; }
            const QString query = !album.isEmpty() ? artist + " " + album
                                                   : artist + " " + title;
            QUrl url(u"https://openapi.tidal.com/v2/searchResults"_s);
            QUrlQuery q;
            q.addQueryItem("countryCode", "US");
            q.addQueryItem("query", query);
            url.setQuery(q);
            QNetworkRequest req(url);
            req.setTransferTimeout(8000);
            req.setRawHeader("Authorization", "Bearer " + token->toUtf8());
            req.setRawHeader("Accept", "application/vnd.api+json");
            QNetworkReply* reply = oauth->nam_.get(req);
            QObject::connect(reply, &QNetworkReply::finished, oauth,
                             [reply, size, done = std::move(done)] {
                reply->deleteLater();
                if (reply->error() != QNetworkReply::NoError) { done(std::nullopt); return; }
                const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
                const QJsonArray included = root.value("included").toArray();
                for (const auto& v : included) {
                    const QJsonObject a = v.toObject();
                    if (a.value("type").toString() != "albums") continue;
                    AlbumInfo info;
                    info.source = "tidal";
                    const QJsonArray images = a.value("attributes")
                        .toObject().value("imageLinks").toArray();
                    QString best_url;
                    for (const auto& img : images) {
                        const QJsonObject im = img.toObject();
                        const int w = im.value("width").toInt(-1);
                        const QString href = im.value("href").toString();
                        if (!href.isEmpty() && w >= 0 && w <= size * 2)
                            best_url = href;
                    }
                    if (best_url.isEmpty() && !images.isEmpty())
                        best_url = images.first().toObject().value("href").toString();
                    info.cover_url = best_url;
                    const QJsonArray links = a.value("attributes").toObject()
                        .value("externalLinks").toArray();
                    if (!links.isEmpty())
                        info.album_url = links.at(0).toObject().value("href").toString();
                    if (!info.cover_url.isEmpty()) { done(info); return; }
                }
                done(std::nullopt);
            });
        });
    }

    api::oauth2::OAuth2Api* oauth() { return oauth_; }

private:
    api::oauth2::OAuth2Api* oauth_;
    int cover_size_;
};

// api::music::DeezerApi — https://api.deezer.com/search/album
class DeezerApi : public AbstractApi {
public:
    explicit DeezerApi(int cover_size = 500) : cover_size_(cover_size) {}

    void fetch(const QString& artist, const QString& album,
               const QString& title, FetchCallback done) override {
        // prefer artist + album, fall back to title-only queries
        QStringList queries;
        if (!artist.isEmpty() && !album.isEmpty()) queries << artist + " " + album;
        if (!artist.isEmpty() && !title.isEmpty()) queries << artist + " " + title;
        if (!album.isEmpty()) queries << album;
        if (queries.isEmpty()) { done(std::nullopt); return; }
        do_query(queries, 0, std::move(done));
    }

private:
    struct QueryState {
        QStringList queries;
        int index = 0;
        FetchCallback done;
    };

    void do_query(const QStringList& queries, int idx, FetchCallback done) {
        if (idx >= queries.size()) { done(std::nullopt); return; }
        QUrl url(u"https://api.deezer.com/search/album"_s);
        QUrlQuery q;
        q.addQueryItem("q", queries.at(idx));
        q.addQueryItem("limit", "1");
        url.setQuery(q);
        QNetworkRequest req(url);
        req.setTransferTimeout(8000);
        auto state = std::make_shared<QueryState>(QueryState{queries, idx, std::move(done)});
        QNetworkReply* reply = nam_.get(req);
        QObject::connect(reply, &QNetworkReply::finished, &nam_, [this, reply, state] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                qCDebug(logApi) << "Deezer API error:" << reply->errorString();
                do_query(state->queries, state->index + 1, state->done);
                return;
            }
            QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
            QJsonArray data = doc.object().value("data").toArray();
            if (data.isEmpty()) {
                do_query(state->queries, state->index + 1, state->done);
                return;
            }
            QJsonObject albumObj = data.at(0).toObject();
            AlbumInfo info;
            info.cover_url = pick_cover(albumObj);
            info.album_url = albumObj.value("link").toString();
            info.source = "deezer";
            if (info.cover_url.isEmpty()) {
                do_query(state->queries, state->index + 1, state->done);
                return;
            }
            state->done(info);
        });
    }

    QString pick_cover(const QJsonObject& albumObj) const {
        // cover_small 56 / cover_medium 250 / cover_big 500 / cover_xl 1000
        QString key = cover_size_ >= 1000 ? "cover_xl"
                    : cover_size_ >= 500 ? "cover_big"
                    : cover_size_ >= 200 ? "cover_medium" : "cover_small";
        QString url = albumObj.value(key).toString();
        return url.isEmpty() ? albumObj.value("cover_medium").toString() : url;
    }

    QNetworkAccessManager nam_;
    int cover_size_;
};

// api::music::ITunesApi — https://itunes.apple.com/search
class ITunesApi : public AbstractApi {
public:
    explicit ITunesApi(int cover_size = 200) : cover_size_(cover_size) {}

    void fetch(const QString& artist, const QString& album,
               const QString& title, FetchCallback done) override {
        QStringList queries;
        if (!artist.isEmpty() && !album.isEmpty()) queries << artist + " " + album;
        if (!artist.isEmpty() && !title.isEmpty()) queries << artist + " " + title;
        if (queries.isEmpty()) { done(std::nullopt); return; }
        do_query(queries, 0, std::move(done));
    }

private:
    struct QueryState {
        QStringList queries;
        int index = 0;
        FetchCallback done;
    };

    void do_query(const QStringList& queries, int idx, FetchCallback done) {
        if (idx >= queries.size()) { done(std::nullopt); return; }
        QUrl url(u"https://itunes.apple.com/search"_s);
        QUrlQuery q;
        q.addQueryItem("term", queries.at(idx));
        q.addQueryItem("entity", "album");
        q.addQueryItem("limit", "1");
        url.setQuery(q);
        QNetworkRequest req(url);
        req.setTransferTimeout(8000);
        req.setHeader(QNetworkRequest::UserAgentHeader, "Nowcast/0.5");
        auto state = std::make_shared<QueryState>(QueryState{queries, idx, std::move(done)});
        QNetworkReply* reply = nam_.get(req);
        QObject::connect(reply, &QNetworkReply::finished, &nam_, [this, reply, state] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                qCDebug(logApi) << "iTunes API error:" << reply->errorString();
                do_query(state->queries, state->index + 1, state->done);
                return;
            }
            QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
            QJsonArray results = doc.object().value("results").toArray();
            if (results.isEmpty()) {
                do_query(state->queries, state->index + 1, state->done);
                return;
            }
            QJsonObject r = results.at(0).toObject();
            AlbumInfo info;
            info.album_url = r.value("collectionViewUrl").toString();
            info.source = "itunes";
            QString art = r.value("artworkUrl100").toString();
            if (!art.isEmpty()) {
                // scale artworkUrl100 to preferred size (original:
                // preferred_album_cover_size, default 200 since 2.3.6)
                info.cover_url = art;
                info.cover_url.replace(u"100x100bb"_s,
                                       QStringLiteral("%1x%1bb").arg(cover_size_));
            }
            if (info.cover_url.isEmpty()) {
                do_query(state->queries, state->index + 1, state->done);
                return;
            }
            state->done(info);
        });
    }

    QNetworkAccessManager nam_;
    int cover_size_;
};

// api::music::MemoizedApi — in-memory cache over a backend
// (original persists with minimum_cache_duration_seconds)
class MemoizedApi : public AbstractApi {
public:
    explicit MemoizedApi(std::unique_ptr<AbstractApi> backend) : backend_(std::move(backend)) {}

    void fetch(const QString& artist, const QString& album,
               const QString& title, FetchCallback done) override {
        const QString key = artist + u'\x1f' + album + u'\x1f' + title;
        auto it = cache_.find(key);
        if (it != cache_.end()) {
            done(it.value().isEmpty() ? std::nullopt : std::optional(it.value()));
            return;
        }
        backend_->fetch(artist, album, title,
            [this, key, done = std::move(done)](std::optional<AlbumInfo> info) {
                if (info) cache_.insert(key, *info);
                else cache_.insert(key, AlbumInfo{});  // negative cache
                done(std::move(info));
            });
    }

private:
    std::unique_ptr<AbstractApi> backend_;
    QHash<QString, AlbumInfo> cache_;
};

} // namespace music
} // namespace api
