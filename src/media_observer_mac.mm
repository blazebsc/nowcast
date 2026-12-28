// MediaRemote backend for macOS. The private MediaRemote framework is loaded
// at runtime so no build-time SDK headers are needed.
#include "media_observer_mac.h"
#if defined(Q_OS_MACOS)

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#include <dlfcn.h>

#include <QDateTime>
#include <QHash>
#include <QString>

namespace media {

struct PlayerState {
    PlayerInfo info;
    Media media;
};

struct MacObserverImpl {
    typedef void (*GetInfoFn)(dispatch_queue_t, void (^)(CFDictionaryRef));
    typedef void (*GetPidFn)(dispatch_queue_t, void (^)(int));
    typedef void (*GetNameFn)(dispatch_queue_t, void (^)(CFStringRef));
    typedef void (*SendCmdFn)(int, CFDictionaryRef);

    void* handle = nullptr;
    GetInfoFn getInfo = nullptr;
    GetPidFn getPid = nullptr;
    GetNameFn getName = nullptr;
    SendCmdFn sendCmd = nullptr;
    CFStringRef kTitle = nullptr;
    CFStringRef kArtist = nullptr;
    CFStringRef kAlbum = nullptr;
    CFStringRef kAlbumArtist = nullptr;
    CFStringRef kDuration = nullptr;
    CFStringRef kElapsed = nullptr;
    CFStringRef kRate = nullptr;
    SystemMediaObserver* q = nullptr;
    QHash<QString, PlayerState> players;

    void load() {
        if (handle) return;
        handle = dlopen("/System/Library/PrivateFrameworks/MediaRemote.framework/MediaRemote",
                        RTLD_LAZY | RTLD_LOCAL);
        if (!handle) {
            qCWarning(logMedia) << "MediaRemote: framework not available";
            return;
        }
        getInfo = (GetInfoFn)dlsym(handle, "MRMediaRemoteGetNowPlayingInfo");
        getPid = (GetPidFn)dlsym(handle, "MRMediaRemoteGetNowPlayingApplicationPID");
        getName = (GetNameFn)dlsym(handle, "MRMediaRemoteGetNowPlayingApplicationDisplayName");
        sendCmd = (SendCmdFn)dlsym(handle, "MRMediaRemoteSendCommand");
        kTitle = key("kMRMediaRemoteNowPlayingInfoTitle");
        kArtist = key("kMRMediaRemoteNowPlayingInfoArtist");
        kAlbum = key("kMRMediaRemoteNowPlayingInfoAlbum");
        kAlbumArtist = key("kMRMediaRemoteNowPlayingInfoAlbumArtist");
        kDuration = key("kMRMediaRemoteNowPlayingInfoDuration");
        kElapsed = key("kMRMediaRemoteNowPlayingInfoElapsedTime");
        kRate = key("kMRMediaRemoteNowPlayingInfoPlaybackRate");
    }

    CFStringRef key(const char* name) {
        auto p = (CFStringRef*)dlsym(handle, name);
        return p ? *p : nullptr;
    }

    static QString cfString(CFTypeRef v) {
        if (!v || CFGetTypeID(v) != CFStringGetTypeID()) return {};
        char buf[2048];
        if (!CFStringGetCString((CFStringRef)v, buf, sizeof(buf), kCFStringEncodingUTF8))
            return {};
        return QString::fromUtf8(buf);
    }

    static double cfNumber(CFTypeRef v) {
        if (!v || CFGetTypeID(v) != CFNumberGetTypeID()) return 0.0;
        double d = 0.0;
        CFNumberGetValue((CFNumberRef)v, kCFNumberDoubleType, &d);
        return d;
    }

    static CFTypeRef dictValue(CFDictionaryRef dict, CFStringRef k) {
        if (!dict || !k) return nullptr;
        return CFDictionaryGetValue(dict, k);
    }

    void clear_players() {
        for (auto it = players.begin(); it != players.end(); ++it)
            emit q->player_gone(it.key());
        players.clear();
    }

    void handle_info(CFDictionaryRef dict, const QString& bundle, const QString& appName) {
        if (!dict || !q) return;
        const QString title = cfString(dictValue(dict, kTitle));
        const QString artist = cfString(dictValue(dict, kArtist));
        const QString album = cfString(dictValue(dict, kAlbum));
        const QString albumArtist = cfString(dictValue(dict, kAlbumArtist));
        const double duration = cfNumber(dictValue(dict, kDuration));
        const double elapsed = cfNumber(dictValue(dict, kElapsed));
        const double rateVal = cfNumber(dictValue(dict, kRate));
        if (title.isEmpty() && artist.isEmpty()) {
            clear_players();
            return;
        }
        const bool playing = rateVal > 0.0;
        const double rate = rateVal > 0.0 ? rateVal : 1.0;
        QString id = bundle;
        if (id.isEmpty()) {
            QString n = appName.isEmpty() ? QStringLiteral("mac") : appName.toLower();
            n.replace(' ', '-');
            id = n;
        }
        const QString name = appName.isEmpty() ? id : appName;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();

        // drop other players (normally there is only one system now-playing app)
        for (auto it = players.begin(); it != players.end();) {
            if (it.key() != id) {
                emit q->player_gone(it.key());
                it = players.erase(it);
            } else {
                ++it;
            }
        }
        PlayerState& st = players[id];
        const bool is_new = st.info.id.isEmpty();
        bool changed = is_new || st.media.title != title || st.media.artist != artist
            || st.media.album != album || st.media.playing != playing;
        Media m = st.media;
        m.title = title;
        m.artist = artist;
        m.album = album;
        m.album_artist = albumArtist;
        m.playing = playing;
        m.rate = rate;
        if (duration > 0.0) m.length_ms = qint64(duration * 1000.0);
        if (elapsed >= 0.0) m.position_ms = qint64(elapsed * 1000.0);
        m.position_timestamp_ms = now;
        m.player_id = id;
        m.player_name = name;
        if (!changed && m.position_ms && st.media.position_ms && m.playing) {
            const qint64 expected = *st.media.position_ms
                + qint64((now - st.media.position_timestamp_ms) * st.media.rate);
            if (qAbs(*m.position_ms - expected) > 1500) changed = true;
        }
        PlayerInfo info;
        info.id = id;
        info.service_id = id;
        info.bus_name = id;
        info.name = name;
        info.enabled = true;
        st.info = info;
        st.media = m;
        if (changed) emit q->media_updated(info, m);
        if (m.playing) {
            Media tick = m;
            if (tick.position_ms)
                *tick.position_ms += qint64((now - tick.position_timestamp_ms) * tick.rate);
            tick.position_timestamp_ms = now;
            emit q->progress_tick(info, tick);
        }
    }

    void fetch(dispatch_queue_t queue, const QString& bundle, const QString& name) {
        if (!getInfo) return;
        getInfo(queue, ^(CFDictionaryRef info) {
            handle_info(info, bundle, name);
        });
    }

    void poll() {
        if (!getInfo) return;
        dispatch_queue_t queue = dispatch_get_main_queue();
        auto ask_info = [this, queue](const QString& bundle, const QString& name) {
            if (getInfo) getInfo(queue, ^(CFDictionaryRef info) {
                handle_info(info, bundle, name);
            });
        };
        if (!getPid) {
            ask_info(QString(), QString());
            return;
        }
        getPid(queue, ^(int pid) {
            QString bundle, name;
            NSRunningApplication* app =
                [NSRunningApplication runningApplicationWithProcessIdentifier:pid];
            if (app) {
                if (app.bundleIdentifier)
                    bundle = QString::fromNSString(app.bundleIdentifier);
                if (app.localizedName)
                    name = QString::fromNSString(app.localizedName);
            }
            if (name.isEmpty() && getName) {
                getName(queue, ^(CFStringRef n) {
                    QString s = cfString(n);
                    ask_info(bundle, s);
                });
            } else {
                ask_info(bundle, name);
            }
        });
    }
};

struct SystemMediaObserver::Impl : MacObserverImpl {};

SystemMediaObserver::SystemMediaObserver(QObject* parent)
    : QObject(parent), impl_(std::make_unique<Impl>()) {
    impl_->q = this;
}

SystemMediaObserver::~SystemMediaObserver() = default;

void SystemMediaObserver::start() {
    if (started_) return;
    started_ = true;
    impl_->load();
    timer_.setInterval(1000);
    connect(&timer_, &QTimer::timeout, this, [this] { impl_->poll(); });
    timer_.start();
    impl_->poll();
}

bool SystemMediaObserver::send_player_command(const QString& player_id, const QString& method) {
    if (!impl_->sendCmd || player_id.isEmpty()) return false;
    // MRMediaRemoteCommand: Play=0, Pause=1, TogglePlayPause=2, Next=4, Previous=5
    int cmd = 2;
    if (method == "Next") cmd = 4;
    else if (method == "Previous") cmd = 5;
    else if (method == "Play") cmd = 0;
    else if (method == "Pause") cmd = 1;
    impl_->sendCmd(cmd, nullptr);
    return true;
}

} // namespace media

#endif // Q_OS_MACOS
