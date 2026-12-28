// api::LoonMediaAmender support: independent client for the loon cover proxy
// protocol (github.com/ungive/loon, protocol spec in api/messages.proto; the
// reference implementation is all-rights-reserved, this is written from the
// public wire format for interoperability).
//
// Session flow (server-initiated):
//   connect → server sends Hello{base_url, client_id, connection_secret, constraints}
//   client registers content locally and derives its public URL:
//     base_url + "/" + client_id + "/" + base64url_nopad(HMAC-SHA256(
//         key = connection_secret, msg = client_id + "/" + path)) + "/" + path
//   no bytes are uploaded until a third party fetches that URL; then:
//   server sends Request{id, path} → client answers with
//     ContentHeader{request_id=id, content_type, content_size, max_cache_duration?, filename?}
//     ContentChunk{request_id=id, sequence, data}* (chunk_size from constraints)
//   → server replies Success{request_id}; unknown paths get EmptyResponse{request_id}.
//   Server Close / disconnect → reconnect with backoff, all old URLs become invalid.
#pragma once

#include <QObject>
#include <QWebSocket>
#include <QNetworkRequest>
#include <QSslConfiguration>
#include <QSslCertificate>
#include <QMessageAuthenticationCode>
#include <QCryptographicHash>
#include <QFile>
#include <QTimer>
#include <QDateTime>
#include <QHash>
#include <QVector>
#include <QByteArray>
#include <QLoggingCategory>
#include <functional>
#include <optional>

Q_DECLARE_LOGGING_CATEGORY(logLoon)

namespace api {

// ---- minimal protobuf wire encoding (varint / length-delimited only) ----
namespace pb {

inline void put_varint(QByteArray& out, quint64 v) {
    while (v > 0x7F) {
        out.append(char((v & 0x7F) | 0x80));
        v >>= 7;
    }
    out.append(char(v));
}

inline void put_bytes(QByteArray& out, int field, const QByteArray& value) {
    put_varint(out, (quint64(field) << 3) | 2);
    put_varint(out, quint64(value.size()));
    out.append(value);
}

inline void put_uint(QByteArray& out, int field, quint64 value) {
    if (value == 0) return;   // proto3: skip default values
    put_varint(out, (quint64(field) << 3) | 0);
    put_varint(out, value);
}

struct Reader {
    const char* p = nullptr;
    const char* end = nullptr;
    bool ok = true;

    Reader() = default;
    explicit Reader(const QByteArray& b) : p(b.constData()), end(b.constData() + b.size()) {}
    Reader(const char* data, int len) : p(data), end(data + len) {}

    bool at_end() const { return p >= end; }

    bool read_varint(quint64& out) {
        out = 0;
        int shift = 0;
        while (p < end) {
            const quint8 b = quint8(*p++);
            out |= quint64(b & 0x7F) << shift;
            if (!(b & 0x80)) return true;
            shift += 7;
            if (shift > 63) return false;
        }
        return false;
    }

    // returns field number and sets wire_type; nullopt at end/error
    std::optional<int> tag(int& wire_type) {
        if (p >= end) return std::nullopt;
        quint64 key = 0;
        if (!read_varint(key)) { ok = false; return std::nullopt; }
        wire_type = int(key & 7);
        return int(key >> 3);
    }

    QByteArray read_len() {
        quint64 len = 0;
        if (!read_varint(len) || len > quint64(end - p)) { ok = false; return {}; }
        QByteArray v(p, int(len));
        p += len;
        return v;
    }

    quint64 read_uint() {
        quint64 v = 0;
        if (!read_varint(v)) ok = false;
        return v;
    }

    void skip(int wire_type) {
        if (wire_type == 0) read_uint();
        else if (wire_type == 2) read_len();
        else ok = false;
    }
};

} // namespace pb

struct LoonConstraints {
    quint64 chunk_size = 48 * 1024;
    quint64 max_content_size = 8 * 1024 * 1024;
    QStringList accepted_content_types;
    quint32 cache_duration = 3600;
};

class LoonClient : public QObject {
    Q_OBJECT
public:
    explicit LoonClient(const QString& address, QObject* parent = nullptr)
        : QObject(parent), address_(address) {
        reconnect_timer_.setSingleShot(true);
        connect(&reconnect_timer_, &QTimer::timeout, this, [this] {
            if (started_) connect_now();
        });
        pending_timer_.setInterval(250);
        connect(&pending_timer_, &QTimer::timeout, this, &LoonClient::expire_pending);
        hello_timer_.setSingleShot(true);
        connect(&hello_timer_, &QTimer::timeout, this, [this] {
            qCWarning(logLoon) << "loon: no Hello from server, reconnecting";
            drop_connection();
        });
    }

    ~LoonClient() override { stop(); }

    // Live-apply all connection settings (address, "user:password" basic auth,
    // enabled). Reconnects once when any of them changed while started.
    void configure(const QString& address, const QString& user_password, bool enabled) {
        const bool changed = address != address_ || user_password != basic_auth_;
        address_ = address;
        basic_auth_ = user_password;
        if (!enabled) { stop(); return; }
        if (!started_) { start(); return; }
        if (changed) {
            drop_connection();
            reconnect_timer_.stop();
            connect_now();
        }
    }
    void set_address(const QString& address) {
        if (address == address_) return;
        address_ = address;
        if (started_) {
            drop_connection();
            reconnect_timer_.stop();
            connect_now();
        }
    }
    QString address() const { return address_; }

    // "user:password" for self-hosted proxies that require basic auth
    void set_basic_authorization(const QString& user_password) {
        if (user_password == basic_auth_) return;
        basic_auth_ = user_password;
        if (started_) {
            drop_connection();
            reconnect_timer_.stop();
            connect_now();
        }
    }

    void start() {
        if (started_) return;
        started_ = true;
        connect_now();
    }

    void stop() {
        started_ = false;
        reconnect_timer_.stop();
        hello_timer_.stop();
        if (socket_) drop_connection();
        fail_pending();
    }

    bool ready() const { return ready_; }
    QString base_url() const { return base_url_; }
    QString client_id() const { return client_id_; }

    // Public URL for a path registered on the current connection ("" if none).
    QString url_for(const QString& path) const {
        if (!ready_ || !contents_.contains(path)) return {};
        return make_url(path);
    }

    // Register content and resolve its public URL. Delivered immediately when
    // connected, otherwise when Hello arrives (or "" after timeout_ms / stop).
    void register_content(const QByteArray& content, const QString& content_type,
                          const QString& path, int timeout_ms,
                          std::function<void(QString)> done) {
        Register reg{content, content_type, path, std::move(done)};
        if (path.isEmpty() || content_type.isEmpty()) {
            if (reg.done) reg.done({});
            return;
        }
        if (!ready_) {
            reg.expires_at_ms = QDateTime::currentMSecsSinceEpoch() + qMax(0, timeout_ms);
            pending_.append(std::move(reg));
            if (!pending_timer_.isActive()) pending_timer_.start();
            return;
        }
        finish_register(std::move(reg));
    }

    // convenience overload used by the amender
    void upload(const QByteArray& content, const QString& content_type,
                const QString& path, std::function<void(QString)> done) {
        register_content(content, content_type, path, 4000, std::move(done));
    }

    void unregister_content(const QString& path) {
        contents_.remove(path);
    }

    bool is_registered(const QString& path) const { return contents_.contains(path); }

    // Exposed for tests: request URL derivation from a Hello message.
    static QString derive_url(const QString& base_url, const QString& client_id,
                              const QByteArray& connection_secret, const QString& path) {
        const QByteArray msg = client_id.toUtf8() + "/" + path.toUtf8();
        const QByteArray mac = QMessageAuthenticationCode::hash(
            msg, connection_secret, QCryptographicHash::Sha256);
        const QByteArray enc = mac.toBase64(QByteArray::Base64UrlEncoding
                                            | QByteArray::OmitTrailingEquals);
        return base_url + "/" + client_id + "/" + QString::fromLatin1(enc) + "/" + path;
    }

signals:
    void ready_changed();
    // Connection lost: every URL handed out before is dead; re-register content.
    void urls_invalidated();

private:
    struct Register {
        QByteArray content;
        QString content_type;
        QString path;
        std::function<void(QString)> done;
        qint64 expires_at_ms = 0;
    };
    struct Content {
        QByteArray data;
        QString content_type;
        QString filename;
        quint32 max_cache_duration = 0;
    };

    QString make_url(const QString& path) const {
        return derive_url(base_url_, client_id_, connection_secret_, path);
    }

    void connect_now() {
        if (!started_ || socket_) return;
        reset_session();
        socket_ = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
        QList<QSslCertificate> ca;
        for (const char* res : {":/identities/proxy-clients-cert.pem",
                                ":/identities/proxy-server-cert.pem"}) {
            QFile f(res);
            if (f.open(QIODevice::ReadOnly))
                ca += QSslCertificate::fromData(f.readAll(), QSsl::Pem);
        }
        if (!ca.isEmpty()) {
            QSslConfiguration ssl = socket_->sslConfiguration();
            ssl.addCaCertificates(ca);
            socket_->setSslConfiguration(ssl);
        }
        connect(socket_, &QWebSocket::connected, this, [this] {
            if (socket_) hello_timer_.start(10000);
        });
        connect(socket_, &QWebSocket::disconnected, this, &LoonClient::drop_connection);
        auto on_error = [this](QAbstractSocket::SocketError) {
            if (!socket_) return;
            qCDebug(logLoon) << "loon: error" << socket_->errorString();
            if (socket_->state() == QAbstractSocket::UnconnectedState)
                drop_connection();
        };
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        connect(socket_, &QWebSocket::errorOccurred, this, on_error);
#else
        connect(socket_, QOverload<QAbstractSocket::SocketError>::of(&QWebSocket::error),
                this, on_error);
#endif
        connect(socket_, &QWebSocket::binaryMessageReceived,
                this, &LoonClient::on_binary_message);
        connect(socket_, &QWebSocket::textMessageReceived, this, [this](const QString&) {
            qCWarning(logLoon) << "loon: unexpected text message";
            drop_connection();
        });
        QNetworkRequest req{QUrl(address_)};
        if (!basic_auth_.isEmpty()) {
            const QByteArray cred = QByteArray(basic_auth_.toUtf8()).toBase64();
            req.setRawHeader("Authorization", "Basic " + cred);
        }
        socket_->open(req);
    }

    // Drop the current connection (or failed attempt), clean up and schedule
    // a reconnect if the client is still started.
    void drop_connection() {
        if (!socket_) return;
        QWebSocket* s = socket_;
        socket_ = nullptr;
        s->disconnect(this);
        s->abort();
        s->deleteLater();
        hello_timer_.stop();
        const bool was_ready = ready_;
        reset_session();
        fail_pending();
        if (was_ready) emit urls_invalidated();
        if (started_) {
            reconnect_timer_.start(reconnect_ms_);
            reconnect_ms_ = qMin(reconnect_ms_ * 2, 30000);
        }
    }

    void reset_session() {
        ready_ = false;
        has_hello_ = false;
        base_url_.clear();
        client_id_.clear();
        connection_secret_.clear();
        constraints_ = LoonConstraints{};
        contents_.clear();
        requests_.clear();
    }

    void fail_pending() {
        const auto pending = std::move(pending_);
        pending_.clear();
        pending_timer_.stop();
        for (const auto& p : pending)
            if (p.done) p.done({});
    }

    void expire_pending() {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QVector<Register> keep;
        QVector<Register> expired;
        for (auto& p : pending_) {
            if (p.expires_at_ms <= now) expired.append(std::move(p));
            else keep.append(std::move(p));
        }
        pending_ = std::move(keep);
        if (pending_.isEmpty()) pending_timer_.stop();
        for (auto& p : expired)
            if (p.done) p.done({});
    }

    void finish_register(Register reg) {
        auto done = std::move(reg.done);
        if (reg.content.size() > qint64(constraints_.max_content_size)) {
            qCWarning(logLoon) << "loon: content too large" << reg.path
                               << reg.content.size() << ">"
                               << constraints_.max_content_size;
            if (done) done({});
            return;
        }
        Content c;
        c.data = std::move(reg.content);
        c.content_type = reg.content_type;
        c.max_cache_duration = constraints_.cache_duration;
        c.filename = reg.path.section('/', -1);
        contents_.insert(reg.path, std::move(c));
        if (done) done(make_url(reg.path));
    }

    void send_client_message(int oneof_field, const QByteArray& payload) {
        if (!socket_) return;
        QByteArray msg;
        pb::put_bytes(msg, oneof_field, payload);
        socket_->sendBinaryMessage(msg);
    }

    void send_empty_response(quint64 request_id) {
        QByteArray body;
        pb::put_uint(body, 1, request_id);
        send_client_message(1, body);
    }

    void on_binary_message(const QByteArray& data) {
        pb::Reader r(data);
        while (r.ok && !r.at_end()) {
            int wire = 0;
            const auto field = r.tag(wire);
            if (!field) break;
            if (wire != 2) { r.ok = false; break; }
            const QByteArray body = r.read_len();
            if (!r.ok) break;
            if (!has_hello_) {
                if (*field != 1) {
                    qCWarning(logLoon) << "loon: first server message is not Hello";
                    drop_connection();
                    return;
                }
                on_hello(body);
                if (!socket_) return;
                continue;
            }
            switch (*field) {
            case 1: on_hello(body); break;            // second Hello is a protocol error
            case 2: on_request(body); break;          // ServerMessage.request
            case 3: on_success(body); break;          // ServerMessage.success
            case 4: on_request_closed(body); break;   // ServerMessage.request_closed
            case 5: on_close(body); break;            // ServerMessage.close
            default: break;
            }
            if (!socket_) return;
        }
        if (!r.ok && socket_) {
            qCWarning(logLoon) << "loon: malformed server message";
            drop_connection();
        }
    }

    void on_hello(const QByteArray& body) {
        if (has_hello_) {
            // second Hello on the same connection
            qCWarning(logLoon) << "loon: received more than one Hello";
            drop_connection();
            return;
        }
        pb::Reader r(body);
        QString base_url, client_id;
        QByteArray secret;
        LoonConstraints constraints;
        while (r.ok && !r.at_end()) {
            int wire = 0;
            const auto field = r.tag(wire);
            if (!field) break;
            if (*field == 1 && wire == 2) base_url = QString::fromUtf8(r.read_len());
            else if (*field == 2 && wire == 2) client_id = QString::fromUtf8(r.read_len());
            else if (*field == 3 && wire == 2) secret = r.read_len();
            else if (*field == 4 && wire == 2) {
                const QByteArray constraints_body = r.read_len();
                pb::Reader c(constraints_body);
                while (c.ok && !c.at_end()) {
                    int w2 = 0;
                    const auto f2 = c.tag(w2);
                    if (!f2) break;
                    if (*f2 == 1 && w2 == 0) constraints.chunk_size = c.read_uint();
                    else if (*f2 == 2 && w2 == 0) constraints.max_content_size = c.read_uint();
                    else if (*f2 == 3 && w2 == 2)
                        constraints.accepted_content_types.append(QString::fromUtf8(c.read_len()));
                    else if (*f2 == 4 && w2 == 0) constraints.cache_duration = quint32(c.read_uint());
                    else c.skip(w2);
                }
            } else r.skip(wire);
        }
        if (!r.ok || base_url.isEmpty() || client_id.isEmpty() || secret.isEmpty()) {
            qCWarning(logLoon) << "loon: invalid Hello";
            drop_connection();
            return;
        }
        if (constraints.chunk_size == 0) constraints.chunk_size = 48 * 1024;
        base_url_ = base_url;
        client_id_ = client_id;
        connection_secret_ = secret;
        constraints_ = constraints;
        has_hello_ = true;
        ready_ = true;
        hello_timer_.stop();
        reconnect_ms_ = 1000;
        qCInfo(logLoon) << "loon: ready," << "chunk_size =" << constraints_.chunk_size;
        emit ready_changed();
        // flush registrations that were waiting for the connection
        auto pending = std::move(pending_);
        pending_.clear();
        pending_timer_.stop();
        for (auto& p : pending) {
            if (!socket_) return;
            finish_register(std::move(p));
        }
    }

    void on_request(const QByteArray& body) {
        pb::Reader r(body);
        quint64 request_id = 0;
        QString path;
        while (r.ok && !r.at_end()) {
            int wire = 0;
            const auto field = r.tag(wire);
            if (!field) break;
            if (*field == 1 && wire == 0) request_id = r.read_uint();
            else if (*field == 3 && wire == 2) path = QString::fromUtf8(r.read_len());
            else r.skip(wire);
        }
        if (!r.ok || request_id == 0) return;
        const auto it = contents_.constFind(path);
        if (it == contents_.constEnd()) {
            qCInfo(logLoon) << "loon: empty response for unknown path" << path;
            send_empty_response(request_id);
            return;
        }
        const Content& c = it.value();
        QByteArray header;
        pb::put_uint(header, 1, request_id);
        pb::put_bytes(header, 2, c.content_type.toUtf8());
        pb::put_uint(header, 3, quint64(c.data.size()));
        if (c.max_cache_duration > 0) pb::put_uint(header, 4, c.max_cache_duration);
        if (!c.filename.isEmpty()) pb::put_bytes(header, 5, c.filename.toUtf8());
        send_client_message(2, header);
        quint64 sequence = 0;
        const int chunk_size = int(constraints_.chunk_size);
        for (qint64 off = 0; off < c.data.size(); off += chunk_size) {
            QByteArray chunk;
            pb::put_uint(chunk, 1, request_id);
            pb::put_uint(chunk, 2, sequence++);
            pb::put_bytes(chunk, 3, c.data.mid(int(off), chunk_size));
            send_client_message(3, chunk);
        }
        requests_.insert(request_id, path);
    }

    void on_success(const QByteArray& body) {
        pb::Reader r(body);
        quint64 request_id = 0;
        while (r.ok && !r.at_end()) {
            int wire = 0;
            const auto field = r.tag(wire);
            if (!field) break;
            if (*field == 1 && wire == 0) request_id = r.read_uint();
            else r.skip(wire);
        }
        if (requests_.remove(request_id) > 0)
            qCDebug(logLoon) << "loon: request" << request_id << "served";
    }

    void on_request_closed(const QByteArray& body) {
        pb::Reader r(body);
        quint64 request_id = 0;
        QString message;
        while (r.ok && !r.at_end()) {
            int wire = 0;
            const auto field = r.tag(wire);
            if (!field) break;
            if (*field == 1 && wire == 0) request_id = r.read_uint();
            else if (*field == 2 && wire == 2) message = QString::fromUtf8(r.read_len());
            else r.skip(wire);
        }
        if (requests_.remove(request_id) > 0)
            qCWarning(logLoon) << "loon: request" << request_id << "closed:" << message;
    }

    void on_close(const QByteArray& body) {
        pb::Reader r(body);
        quint64 reason = 0;
        QString message;
        while (r.ok && !r.at_end()) {
            int wire = 0;
            const auto field = r.tag(wire);
            if (!field) break;
            if (*field == 1 && wire == 0) reason = r.read_uint();
            else if (*field == 2 && wire == 2) message = QString::fromUtf8(r.read_len());
            else r.skip(wire);
        }
        qCWarning(logLoon) << "loon: server closed session, reason" << reason << message;
        drop_connection();
    }

    QString address_;
    QString basic_auth_;
    QWebSocket* socket_ = nullptr;
    bool started_ = false;
    bool ready_ = false;
    bool has_hello_ = false;
    QString base_url_;
    QString client_id_;
    QByteArray connection_secret_;
    LoonConstraints constraints_;
    QHash<QString, Content> contents_;
    QHash<quint64, QString> requests_;
    QVector<Register> pending_;
    QTimer reconnect_timer_;
    QTimer pending_timer_;
    QTimer hello_timer_;
    int reconnect_ms_ = 1000;
};

} // namespace api
