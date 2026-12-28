// ui::Tray — tray icon reflecting presence activity, with a richer menu:
// now playing line, transport controls, per-player toggles, sharing, settings.
#pragma once

#include <QSystemTrayIcon>
#include <QApplication>
#include <QMenu>
#include <QIcon>
#include <QPixmap>
#include <QAction>

namespace ui {

enum class TrayState { Off, Idle, Active };

inline QIcon tray_icon(TrayState state) {
    switch (state) {
    case TrayState::Active: return QIcon(":/icons/tray-active.png");
    case TrayState::Idle:   return QIcon(":/icons/tray-idle.png");
    case TrayState::Off:    return QIcon(":/icons/tray-off.png");
    }
    return QIcon();
}

class Tray : public QSystemTrayIcon {
    Q_OBJECT
public:
    explicit Tray(QObject* parent = nullptr) : QSystemTrayIcon(parent) {
        menu_.setAttribute(Qt::WA_TranslucentBackground);
        setToolTip("Nowcast");
        setIcon(QIcon(":/icons/app-icon.png"));
        setIcon(tray_icon(TrayState::Idle));

        now_action_ = menu_.addAction("Nothing playing");
        now_action_->setEnabled(false);
        menu_.addSeparator();

        prev_action_ = menu_.addAction("Previous");
        play_action_ = menu_.addAction("Play / Pause");
        next_action_ = menu_.addAction("Next");
        for (QAction* a : {prev_action_, play_action_, next_action_})
            a->setEnabled(false);
        connect(prev_action_, &QAction::triggered, this, [this] { emit control_requested("Previous"); });
        connect(play_action_, &QAction::triggered, this, [this] { emit control_requested("PlayPause"); });
        connect(next_action_, &QAction::triggered, this, [this] { emit control_requested("Next"); });

        menu_.addSeparator();
        menu_.addMenu(players_menu_);
        toggle_ = menu_.addAction("Share media");
        toggle_->setCheckable(true);
        toggle_->setChecked(true);
        connect(toggle_, &QAction::toggled, this, &Tray::sharing_toggled);
        menu_.addAction("Settings", this, &Tray::settings_requested);
        menu_.addSeparator();
        menu_.addAction("Quit", qApp, &QCoreApplication::quit);
        setContextMenu(&menu_);
        show();
    }

    QMenu* players_menu() { return players_menu_; }

    void set_sharing(bool on) {
        const QSignalBlocker block(toggle_);
        toggle_->setChecked(on);
    }

    void set_now_playing(const QString& title, const QString& artist, const QString& icon_path) {
        if (title.isEmpty()) {
            now_action_->setText("Nothing playing");
            now_action_->setIcon(QIcon(":/icons/app-icon.png"));
        } else {
            now_action_->setText(artist.isEmpty() ? title : title + " — " + artist);
            now_action_->setIcon(icon_path.isEmpty() ? QIcon(":/icons/app-icon.png")
                                                     : QIcon(icon_path));
        }
        const bool has = !title.isEmpty();
        prev_action_->setEnabled(has);
        play_action_->setEnabled(has);
        next_action_->setEnabled(has);
    }

public slots:
    void set_state(TrayState state) {
        setIcon(tray_icon(state));
        if (state == TrayState::Active) setToolTip("Nowcast — sharing media");
        else if (state == TrayState::Idle) setToolTip("Nowcast — waiting for media");
        else setToolTip("Nowcast — sharing disabled");
    }

signals:
    void sharing_toggled(bool enabled);
    void settings_requested();
    void control_requested(const QString& method);

private:
    QMenu menu_;
    QMenu* players_menu_ = new QMenu("Players", &menu_);
    QAction* now_action_ = nullptr;
    QAction* prev_action_ = nullptr;
    QAction* play_action_ = nullptr;
    QAction* next_action_ = nullptr;
    QAction* toggle_ = nullptr;
};

} // namespace ui
