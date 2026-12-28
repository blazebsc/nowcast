// media::SystemMediaObserver (macOS / MediaRemote): watches the system
// now-playing app via the private MediaRemote framework (loaded at runtime).
// Selected by system_media_observer.h on macOS; implemented in
// media_observer_mac.mm.
#pragma once
// Included via system_media_observer.h on macOS only.

#include "media.h"

#include <QObject>
#include <QTimer>
#include <QLoggingCategory>
#include <memory>

Q_DECLARE_LOGGING_CATEGORY(logMedia)

namespace media {

class SystemMediaObserver : public QObject {
    Q_OBJECT
public:
    explicit SystemMediaObserver(QObject* parent = nullptr);
    ~SystemMediaObserver() override;

    void start();
    bool send_player_command(const QString& player_id, const QString& method);

signals:
    void media_updated(const media::PlayerInfo& player, const media::Media& media);
    void progress_tick(const media::PlayerInfo& player, const media::Media& media);
    void player_gone(const QString& player_id);

private:
    friend struct MacObserverImpl;
    struct Impl;
    std::unique_ptr<Impl> impl_;
    QTimer timer_;
    bool started_ = false;
};

} // namespace media

