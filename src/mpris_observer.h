// media::SystemMediaObserver (Linux / MPRIS): watches all MPRIS players on the
// session bus. Selected by system_media_observer.h on Linux.
#pragma once

#include "media.h"
#include "mpris_id.h"

#include <QObject>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QTimer>
#include <QDateTime>
#include <QElapsedTimer>
#include <QLoggingCategory>

Q_DECLARE_LOGGING_CATEGORY(logMedia)

using namespace Qt::Literals::StringLiterals;

namespace media {

class SystemMediaObserver : public QObject {
    Q_OBJECT
public:
    explicit SystemMediaObserver(QObject* parent = nullptr) : QObject(parent) {}

    // Start watching the session bus. Must be called after the consumer connected
    // to media_updated(): players already running are enumerated synchronously
    // here, and emitting their initial state from the constructor used to lose
    // the currently playing track at startup.
    void start() {
        if (started_) return;
        started_ = true;
        auto conn = QDBusConnection::sessionBus();
        // new/removed players
        connect(conn.interface(), &QDBusConnectionInterface::serviceOwnerChanged,
                this, &SystemMediaObserver::on_service_owner_changed);
        // position refresh (MPRIS Position is not always signalled)
        poll_timer_.setInterval(1000);
        connect(&poll_timer_, &QTimer::timeout, this, &SystemMediaObserver::poll_positions);
        poll_timer_.start();
        // enumerate players that are already running
        QDBusReply<QStringList> names = conn.interface()->registeredServiceNames();
        if (names.isValid()) {
            for (const QString& n : names.value())
                if (n.startsWith(u"org.mpris.MediaPlayer2.")) attach_player(n);
        }
    }

    // MPRIS transport control: PlayPause / Next / Previous / Play / Pause / Stop
    bool send_player_command(const QString& player_ref, const QString& method) {
        for (auto it = players_.begin(); it != players_.end(); ++it) {
            const PlayerInfo& info = it.value().info;
            if (info.bus_name != player_ref && info.id != player_ref
                && info.service_id != player_ref) continue;
            QDBusMessage msg = QDBusMessage::createMethodCall(
                it.value().info.bus_name, "/org/mpris/MediaPlayer2",
                "org.mpris.MediaPlayer2.Player", method);
            QDBusConnection::sessionBus().asyncCall(msg);
            return true;
        }
        return false;
    }

signals:
    // mirrors Application::on_source_detected(…): one MediaOrigin per player update
    void media_updated(const media::PlayerInfo& player, const media::Media& media);
    // every poll tick for a playing player (used for listening-time statistics)
    void progress_tick(const media::PlayerInfo& player, const media::Media& media);
    void player_gone(const QString& player_id);

private slots:
    void on_service_owner_changed(const QString& name, const QString& oldOwner, const QString& newOwner) {
        if (!name.startsWith(u"org.mpris.MediaPlayer2.")) return;
        if (newOwner.isEmpty()) {
            detach_owner(oldOwner);
        } else {
            // owner change (player restarted): drop the old connection, attach fresh
            if (!oldOwner.isEmpty()) detach_owner(oldOwner);
            attach_player(name);
        }
    }

    void on_properties_changed(const QDBusMessage& msg) {
        // msg.service() is the sender's UNIQUE name; players_ is keyed by it
        const QString owner = msg.service();
        if (msg.arguments().size() < 2) return;
        const QString iface = msg.arguments().at(0).toString();
        QVariantMap changed = qdbus_cast<QVariantMap>(msg.arguments().at(1));
        const QStringList invalidated = msg.arguments().size() >= 3
            ? msg.arguments().at(2).toStringList() : QStringList();
        auto it = players_.find(owner);
        if (it == players_.end()) return;
        if (iface == u"org.mpris.MediaPlayer2") {
            if (changed.contains("Identity") || invalidated.contains("Identity")) {
                const QVariant identity = get_property(
                    it.value().info.bus_name, "org.mpris.MediaPlayer2", "Identity");
                if (identity.isValid() && !identity.toString().isEmpty()) {
                    it.value().info.name = identity.toString();
                    emit_media(it.value());
                }
            }
            return;
        }
        if (iface == u"org.mpris.MediaPlayer2.Player") {
            // Some players only list changed properties in `invalidated`.
            auto fetch = [&](const char* prop) {
                const QVariant v = get_property(it.value().info.bus_name,
                    "org.mpris.MediaPlayer2.Player", QString::fromLatin1(prop));
                if (v.isValid()) changed.insert(QString::fromLatin1(prop), v);
            };
            if (!changed.contains("Metadata") && invalidated.contains("Metadata")) fetch("Metadata");
            if (!changed.contains("PlaybackStatus") && invalidated.contains("PlaybackStatus"))
                fetch("PlaybackStatus");
            if (!changed.contains("Rate") && invalidated.contains("Rate")) fetch("Rate");
            if (changed.contains("Metadata")) {
                it.value().media = parse_metadata(it.value().info, changed.value("Metadata"));
                it.value().has_media_state = true;
                refresh_position(it.value(), /*force=*/true);   // new track: drop old position
            }
            if (changed.contains("PlaybackStatus")) {
                it.value().media.playing = changed.value("PlaybackStatus").toString() == u"Playing";
                it.value().has_media_state = true;
                // exact position on every state change (resume or pause)
                refresh_position(it.value(), /*force=*/true);
            }
            if (changed.contains("Rate")) it.value().media.rate = changed.value("Rate").isValid() ? changed.value("Rate").toDouble() : 1.0;
            emit_media(it.value());
        }
    }

    void poll_positions() {
        for (auto it = players_.begin(); it != players_.end(); ++it) {
            // poll paused players too so seeks while paused are picked up
            const bool changed = refresh_position(it.value());
            if (changed) emit_media(it.value());
            if (it.value().media.playing) {
                Media out = extrapolate(it.value().media);
                emit progress_tick(it.value().info, out);
            }
        }
    }

private:
    struct Player {
        PlayerInfo info;
        QString owner;               // unique bus name (":1.123"), the map key
        Media media;
        bool has_media_state = false;
    };

    static QString preprocess_id(const QString& bus) {
        return media::preprocess_mpris_id(bus);
    }

    void attach_player(const QString& bus) {
        // playerctld is a daemon that mirrors whichever real player is active;
        // it duplicates every track under a generic bus name, so ignore it.
        if (bus == u"org.mpris.MediaPlayer2.playerctld") {
            qCInfo(logMedia) << "MPRIS: ignoring aggregator" << bus;
            return;
        }
        auto conn = QDBusConnection::sessionBus();
        const QString owner = conn.interface()->serviceOwner(bus).value();
        if (owner.isEmpty() || players_.contains(owner)) return;
        if (!conn.connect(bus, "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties",
                          "PropertiesChanged", this,
                          SLOT(on_properties_changed(QDBusMessage)))) {
            qCWarning(logMedia) << "MPRIS: failed to subscribe to player" << bus;
            return;
        }
        Player p;
        p.owner = owner;
        p.info.bus_name = bus;
        p.info.id = preprocess_id(bus);
        // Identity + DesktopEntry (media-players identity matchers). Fall back
        // to GetAll when a player does not answer single-property Get.
        QVariant identity = get_property(bus, "org.mpris.MediaPlayer2", "Identity");
        QVariant desktop_entry = get_property(bus, "org.mpris.MediaPlayer2", "DesktopEntry");
        if (!identity.isValid() || !desktop_entry.isValid()) {
            const QVariantMap base = get_all(bus, "org.mpris.MediaPlayer2");
            if (!identity.isValid()) identity = base.value("Identity");
            if (!desktop_entry.isValid()) desktop_entry = base.value("DesktopEntry");
        }
        p.info.name = identity.isValid() ? identity.toString() : p.info.id;
        if (desktop_entry.isValid()) p.info.desktop_entry = desktop_entry.toString();
        p.info.service_id = p.info.id;
        qCInfo(logMedia) << "MPRIS: Player" << p.info.name << "(" << bus << ") detected";
        // initial state
        QVariantMap initial = get_all(bus, "org.mpris.MediaPlayer2.Player");
        if (!initial.isEmpty()) {
            p.media = parse_metadata(p.info, initial.value("Metadata"));
            p.media.playing = initial.value("PlaybackStatus").toString() == u"Playing";
            p.media.rate = initial.value("Rate").isValid() ? initial.value("Rate").toDouble() : 1.0;
            // read Position even when initially paused, so paused media gets a full range
            refresh_position(p, /*force=*/true);
            p.has_media_state = true;
        }
        players_.insert(owner, p);
        emit_media(players_[owner]);
    }

    void detach_owner(const QString& owner) {
        auto it = players_.find(owner);
        if (it == players_.end()) return;
        qCInfo(logMedia) << "MPRIS: Player" << it.value().info.name << "disappeared";
        QDBusConnection::sessionBus().disconnect(it->info.bus_name, "/org/mpris/MediaPlayer2",
            "org.freedesktop.DBus.Properties", "PropertiesChanged", this,
            SLOT(on_properties_changed(QDBusMessage)));
        emit player_gone(it->info.bus_name.isEmpty() ? it->info.id : it->info.bus_name);
        players_.erase(it);
    }

    bool refresh_position(Player& p, bool force = false) {
        QVariant pos = get_property(p.info.bus_name, "org.mpris.MediaPlayer2.Player", "Position");
        if (!pos.isValid()) return false;
        qint64 us = pos.toLongLong();
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (!force && p.media.position_ms) {
            const qint64 actual = us / 1000;
            if (p.media.playing) {
                // ignore micro-jitter; catches seeks too (large diff vs extrapolation)
                qint64 expected = *p.media.position_ms
                    + (now - p.media.position_timestamp_ms) * p.media.rate;
                if (qAbs(actual - expected) < 1500) return false;
            } else if (qAbs(actual - *p.media.position_ms) < 500) {
                return false;   // paused and unchanged
            }
        }
        p.media.position_ms = us / 1000;
        p.media.position_timestamp_ms = now;
        return true;
    }

    Media parse_metadata(const PlayerInfo& info, const QVariant& metadataVar) {
        Media m;
        m.player_id = info.id;
        m.player_name = info.name;
        QVariantMap md = qdbus_cast<QVariantMap>(metadataVar);
        m.title = md.value("xesam:title").toString();
        const QStringList artists = md.value("xesam:artist").toStringList();
        if (!artists.isEmpty()) m.artist = artists.join(u", ");
        else m.artist = md.value("xesam:artist").toString();
        m.album = md.value("xesam:album").toString();
        const QVariant album_artist = md.value("xesam:albumArtist");
        if (album_artist.typeId() == QMetaType::QStringList)
            m.album_artist = album_artist.toStringList().join(u", ");
        else
            m.album_artist = album_artist.toString();
        m.art_url = md.value("mpris:artUrl").toString();
        const QVariant url = md.value("xesam:url");
        if (url.typeId() == QMetaType::QStringList)
            m.url = url.toStringList().value(0);
        else
            m.url = url.toString();
        QVariant len = md.value("mpris:length");
        if (len.isValid()) m.length_ms = len.toLongLong() / 1000;
        return m;
    }

    static Media extrapolate(Media out) {
        // extrapolate live position for consumers (Discord progress bar)
        if (out.position_ms && out.playing) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            *out.position_ms += (now - out.position_timestamp_ms) * out.rate;
            out.position_timestamp_ms = now;
        }
        return out;
    }

    void emit_media(Player& p) {
        if (!p.has_media_state) return;
        emit media_updated(p.info, extrapolate(p.media));
    }

    static QVariant get_property(const QString& service, const QString& iface, const QString& prop) {
        QDBusMessage msg = QDBusMessage::createMethodCall(service, "/org/mpris/MediaPlayer2",
            "org.freedesktop.DBus.Properties", "Get");
        msg << iface << prop;
        QDBusReply<QVariant> r = QDBusConnection::sessionBus().call(msg, QDBus::Block, 2000);
        return r.isValid() ? r.value() : QVariant();
    }

    static QVariantMap get_all(const QString& service, const QString& iface) {
        QDBusMessage msg = QDBusMessage::createMethodCall(service, "/org/mpris/MediaPlayer2",
            "org.freedesktop.DBus.Properties", "GetAll");
        msg << iface;
        QDBusReply<QVariantMap> r = QDBusConnection::sessionBus().call(msg, QDBus::Block, 2000);
        return r.isValid() ? r.value() : QVariantMap();
    }

    QMap<QString, Player> players_;
    QTimer poll_timer_;
    bool started_ = false;
};

} // namespace media
