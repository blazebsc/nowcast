// SettingsWindow: Nowcast's settings UI, branded sidebar, Now Playing
// dashboard with transport controls, Discord-style live preview with accent
// colours, players list with logos/search, preset editor with a test box,
// local listening statistics, and the service/advanced/language/about panels.
#pragma once

#include "settings.h"
#include "media.h"
#include "pipeline.h"
#include "presence_format.h"
#include "services.h"
#include "i18n.h"
#include "theme.h"
#include "ui_widgets.h"
#include "stats.h"
#include "edits_engine.h"
#include "brand.h"

#include <QDialog>
#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDesktopServices>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSet>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <functional>

// Small 14-day activity bar chart for the Statistics panel.
class ActivityChart : public QWidget {
public:
    explicit ActivityChart(QWidget* parent = nullptr) : QWidget(parent) {
        setMinimumHeight(132);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    void set_theme(const QString& accent_hex, bool dark) {
        accent_ = QColor(accent_hex);
        dark_ = dark;
        update();
    }
    void set_data(const QVector<stats::DayEntry>& days) {
        days_ = days;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor track = dark_ ? QColor("#343438") : QColor("#ECECF0");
        const QColor text = dark_ ? QColor("#9A9AA2") : QColor("#98989D");
        const int top = 8, bottom = 20, left = 4, right = 4;
        const int bar_area = height() - top - bottom;
        const int n = qMax(1, days_.size());
        const qreal slot = qreal(width() - left - right) / n;
        const qreal bar_w = qMin<qreal>(22, slot * 0.62);
        qint64 max_ms = 0;
        for (const auto& d : days_) max_ms = qMax(max_ms, d.ms);
        p.setFont(QFont(font().family(), 7));
        for (int i = 0; i < days_.size(); ++i) {
            const qreal x = left + i * slot + (slot - bar_w) / 2;
            const QRectF slot_rect(x, top, bar_w, bar_area);
            p.setPen(Qt::NoPen);
            p.setBrush(track);
            p.drawRoundedRect(slot_rect, 3, 3);
            if (days_[i].ms > 0 && max_ms > 0) {
                const qreal h = qMax<qreal>(4, bar_area * qreal(days_[i].ms) / max_ms);
                QColor c = accent_;
                p.setBrush(c);
                p.drawRoundedRect(QRectF(x, top + bar_area - h, bar_w, h), 3, 3);
            }
            p.setPen(text);
            const QString day = QString::number(QDate::fromString(days_[i].date, Qt::ISODate).day());
            p.drawText(QRectF(left + i * slot, height() - bottom + 3, slot, bottom - 2),
                       Qt::AlignHCenter | Qt::AlignTop, day);
        }
        if (max_ms == 0) {
            p.setPen(text);
            p.drawText(rect().adjusted(0, 0, 0, -10), Qt::AlignCenter,
                       "No listening time yet. Play something!");
        }
    }

private:
    QVector<stats::DayEntry> days_;
    QColor accent_{"#2F7CF6"};
    bool dark_ = true;
};

class SettingsWindow : public QDialog {
    Q_OBJECT
public:
    explicit SettingsWindow(settings::SettingsManager& s, QWidget* parent = nullptr)
        : QDialog(parent), s_(s) {
        setWindowTitle(QStringLiteral("%1 Settings").arg(brand::name()));
        resize(980, 680);
        setMinimumSize(880, 600);

        auto* root = new QHBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->setSpacing(0);
        root->addWidget(make_sidebar());

        stack_ = new QStackedWidget(this);
        root->addWidget(stack_, 1);

        add_panel("nowplaying", "Now Playing", make_now_playing_panel());
        add_panel("appearance", "Appearance", make_appearance_panel());
        add_panel("discord", "Discord", make_discord_panel());
        add_panel("players", "Players", make_players_panel());
        add_panel("metadata", "Metadata", make_metadata_panel());
        add_panel("services", "Services", make_services_panel());
        add_panel("statistics", "Statistics", make_statistics_panel());
        add_panel("general", "General", make_general_panel());
        add_panel("advanced", "Advanced", make_advanced_panel());
        add_panel("language", "Language", make_language_panel());
        add_panel("about", "About", make_about_panel());

        const QString last = s_.remember_last_opened_settings_panel()
                                 ? s_.last_opened_settings_panel()
                                 : QString();
        sidebar_->blockSignals(true);
        const int restore = row_for_id(last.isEmpty() ? QStringLiteral("nowplaying")
                                                      : (last == "welcome" ? "about" : last));
        sidebar_->setCurrentRow(restore >= 0 ? restore : 0);
        sidebar_->blockSignals(false);
        stack_->setCurrentIndex(sidebar_->currentRow());

        connect(sidebar_, &QListWidget::currentRowChanged, stack_, &QStackedWidget::setCurrentIndex);
        connect(sidebar_, &QListWidget::currentRowChanged, this, [this](int row) {
            if (row < 0) return;
            const QString id = sidebar_->item(row)->data(Qt::UserRole).toString();
            if (id == "statistics") refresh_statistics();
            if (id == "nowplaying") refresh_now_playing();
            if (s_.remember_last_opened_settings_panel()) {
                s_.set_last_opened_settings_panel(id);
                s_.save();
            }
        });
        connect(this, &SettingsWindow::settings_changed, this, [this] { refresh_preview(); });

        ui_timer_.setInterval(1000);
        connect(&ui_timer_, &QTimer::timeout, this, &SettingsWindow::on_ui_tick);
        ui_timer_.start();
    }

    // ---- callbacks wired by Application ----
    std::function<QString(const QString&)> player_icon_path;
    std::function<bool()> is_sharing;
    std::function<void(bool)> set_sharing;
    std::function<void(const QString&)> player_control;
    std::function<stats::Snapshot()> stats_provider;
    std::function<void()> clear_stats;
    std::function<QPair<bool, QString>()> discord_state;
    std::function<bool()> app_control_available;

    // ---- data pushed by Application ----
    void update_players(const QMap<QString, QPair<media::PlayerInfo, media::Media>>& players) {
        last_players_ = players;
        rebuild_players_list();
    }

    void update_preview(const pipeline::PipelineMedia& pm) {
        preview_media_ = pm;
        const QString url = pm.album ? pm.album->cover_url : QString();
        ensure_cover(url);
        refresh_now_playing();
        refresh_preview();
        refresh_cover_labels();
    }

    void set_update_status(const QString& text) {
        if (update_status_) update_status_->setText(text);
    }

    void update_discord_status(bool connected, const QString& username) {
        discord_connected_ = connected;
        discord_user_ = username;
        refresh_discord_pills();
    }

public slots:
    void open_category(const QString& id) {
        const int row = row_for_id(id == "welcome" ? QStringLiteral("about") : id);
        if (row >= 0) sidebar_->setCurrentRow(row);
    }

    void apply_language(const QString& code) { Q_UNUSED(code); }

signals:
    void settings_changed();
    void language_changed(const QString& code);
    void theme_changed(ui::theme::Theme theme);
    void update_check_requested();

private:
    // ============================================================ helpers
    int row_for_id(const QString& id) const {
        for (int i = 0; i < sidebar_->count(); ++i)
            if (sidebar_->item(i)->data(Qt::UserRole).toString() == id) return i;
        return -1;
    }

    QWidget* make_sidebar() {
        auto* pane = new QWidget(this);
        pane->setObjectName("sidebarPane");
        pane->setFixedWidth(226);
        auto* v = new QVBoxLayout(pane);
        v->setContentsMargins(14, 18, 12, 12);
        v->setSpacing(4);

        auto* brand_row = new QHBoxLayout();
        brand_row->setSpacing(9);
        auto* logo = new QLabel(pane);
        logo->setPixmap(QIcon(":/icons/app-icon.png").pixmap(26, 26));
        brand_row->addWidget(logo, 0, Qt::AlignVCenter);
        auto* brand_text = new QVBoxLayout();
        brand_text->setSpacing(0);
        auto* name = new QLabel(brand::name(), pane);
        name->setObjectName("sidebarBrand");
        brand_text->addWidget(name);
        auto* tag = new QLabel("for Discord", pane);
        tag->setObjectName("sidebarTagline");
        brand_text->addWidget(tag);
        brand_row->addLayout(brand_text, 1);
        v->addLayout(brand_row);
        v->addSpacing(14);

        sidebar_ = new QListWidget(pane);
        sidebar_->setObjectName("sidebar");
        sidebar_->setIconSize(QSize(17, 17));
        sidebar_->setSpacing(1);
        sidebar_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sidebar_->setFrameShape(QFrame::NoFrame);
        v->addWidget(sidebar_, 1);

        auto* footer = new QLabel(QStringLiteral("Version %1").arg(brand::version()), pane);
        footer->setObjectName("sidebarVersion");
        v->addWidget(footer);
        return pane;
    }

    void add_panel(const QString& id, const QString& title, QWidget* panel) {
        auto* item = new QListWidgetItem(
            QIcon(QStringLiteral(":/icons/tile-%1.png").arg(id)), title, sidebar_);
        item->setData(Qt::UserRole, id);
        stack_->addWidget(panel);
    }

    static void clear_layout(QLayout* layout) {
        QLayoutItem* item;
        while ((item = layout->takeAt(0)) != nullptr) {
            if (QWidget* w = item->widget()) {
                w->deleteLater();
            } else if (QLayout* l = item->layout()) {
                clear_layout(l);
            }
            // for a nested layout, the item is the layout itself
            delete item;
        }
    }

    QWidget* panel_wrapper(QWidget* inner) {
        auto* scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        inner->setAutoFillBackground(false);
        scroll->setWidget(inner);
        return scroll;
    }

    QWidget* make_page(const QString& title, const QString& subtitle) {
        auto* w = new QWidget(this);
        auto* v = new QVBoxLayout(w);
        v->setContentsMargins(32, 26, 32, 28);
        v->setSpacing(16);
        v->addWidget(ui::page_header(title, subtitle, w));
        v->addSpacing(2);
        return w;
    }

    QLabel* intro_label(const QString& text) {
        auto* l = new QLabel(text, this);
        l->setObjectName("muted");
        l->setWordWrap(true);
        return l;
    }

    static void repolish(QWidget* w) {
        w->style()->unpolish(w);
        w->style()->polish(w);
        w->update();
    }

    static void set_pill(QLabel* l, const QString& text, const QString& kind) {
        if (!l) return;
        l->setText(text);
        l->setObjectName(kind);   // "pill" | "pillOn" | "pillOff"
        repolish(l);
    }

    QGroupBox* group(const QString& title, QWidget* parent = nullptr) {
        return new QGroupBox(title, parent ? parent : this);
    }

    // ====================================================== now playing
    QWidget* make_now_playing_panel() {
        QWidget* page = make_page("Now Playing",
            "What you're listening to right now, and what your friends see on Discord.");
        auto* v = qobject_cast<QVBoxLayout*>(page->layout());

        // hero card
        auto* hero = new QFrame(page);
        hero->setObjectName("heroCard");
        auto* h = new QHBoxLayout(hero);
        h->setContentsMargins(20, 20, 20, 20);
        h->setSpacing(20);
        now_cover_ = new QLabel(hero);
        now_cover_->setFixedSize(132, 132);
        h->addWidget(now_cover_, 0, Qt::AlignTop);

        auto* body = new QVBoxLayout();
        body->setSpacing(4);
        auto* pills = new QHBoxLayout();
        pills->setSpacing(8);
        now_player_pill_ = new QLabel("No player", hero);
        now_player_pill_->setObjectName("pill");
        now_state_pill_ = new QLabel("Idle", hero);
        now_state_pill_->setObjectName("pillOff");
        pills->addWidget(now_player_pill_);
        pills->addWidget(now_state_pill_);
        pills->addStretch(1);
        body->addLayout(pills);
        body->addSpacing(6);
        now_title_ = new QLabel("Nothing playing", hero);
        now_title_->setObjectName("trackTitle");
        now_title_->setWordWrap(true);
        body->addWidget(now_title_);
        now_artist_ = new QLabel(QString(), hero);
        now_artist_->setObjectName("trackSub");
        now_artist_->setWordWrap(true);
        body->addWidget(now_artist_);
        now_album_ = new QLabel(QString(), hero);
        now_album_->setObjectName("trackAlbum");
        body->addWidget(now_album_);
        body->addStretch(1);

        now_progress_ = new QProgressBar(hero);
        now_progress_->setObjectName("trackProgress");
        now_progress_->setRange(0, 1000);
        now_progress_->setValue(0);
        now_progress_->setTextVisible(false);
        body->addWidget(now_progress_);
        auto* times = new QHBoxLayout();
        now_pos_ = new QLabel("0:00", hero);
        now_pos_->setObjectName("bigTime");
        now_len_ = new QLabel("0:00", hero);
        now_len_->setObjectName("bigTime");
        times->addWidget(now_pos_);
        times->addStretch(1);
        times->addWidget(now_len_);
        body->addLayout(times);
        body->addSpacing(6);

        auto* transport = new QHBoxLayout();
        transport->setSpacing(8);
        now_prev_btn_ = new QPushButton("Previous", hero);
        now_prev_btn_->setObjectName("transport");
        now_play_btn_ = new QPushButton("Play", hero);
        now_play_btn_->setObjectName("transportPrimary");
        now_next_btn_ = new QPushButton("Next", hero);
        now_next_btn_->setObjectName("transport");
        transport->addWidget(now_prev_btn_);
        transport->addWidget(now_play_btn_);
        transport->addWidget(now_next_btn_);
        transport->addStretch(1);
        body->addLayout(transport);
        h->addLayout(body, 1);
        v->addWidget(hero);

        connect(now_prev_btn_, &QPushButton::clicked, this, [this] {
            if (player_control) player_control("Previous");
        });
        connect(now_play_btn_, &QPushButton::clicked, this, [this] {
            if (player_control) player_control("PlayPause");
        });
        connect(now_next_btn_, &QPushButton::clicked, this, [this] {
            if (player_control) player_control("Next");
        });

        // sharing card
        auto* share = ui::card(page);
        auto* sh = new QHBoxLayout(share);
        sh->setContentsMargins(18, 14, 18, 14);
        sh->setSpacing(12);
        auto* share_text_widget = new QWidget(share);
        share_text_widget->setStyleSheet("background: transparent;");
        auto* share_text = new QVBoxLayout(share_text_widget);
        share_text->setContentsMargins(0, 0, 0, 0);
        share_text->setSpacing(2);
        auto* share_title = new QLabel("Share on Discord", share_text_widget);
        share_title->setStyleSheet("font-weight: 700;");
        share_text->addWidget(share_title);
        now_discord_pill_ = new QLabel("Checking Discord", share_text_widget);
        now_discord_pill_->setObjectName("pill");
        now_discord_pill_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        share_text->addWidget(now_discord_pill_);
        sh->addWidget(share_text_widget, 1);
        now_sharing_toggle_ = new ui::ToggleSwitch(share);
        now_sharing_toggle_->setChecked(is_sharing ? is_sharing() : s_.discord_enabled());
        sh->addWidget(now_sharing_toggle_, 0, Qt::AlignVCenter);
        connect(now_sharing_toggle_, &QAbstractButton::toggled, this, [this](bool on) {
            if (set_sharing) set_sharing(on);
            refresh_discord_pills();
            emit settings_changed();
        });
        v->addWidget(share);

        // session summary cards
        auto* stats_row = new QHBoxLayout();
        stats_row->setSpacing(12);
        stats_row->addWidget(ui::stat_card("Today", now_today_, page));
        stats_row->addWidget(ui::stat_card("This week", now_week_, page));
        stats_row->addWidget(ui::stat_card("All time", now_total_, page));
        stats_row->addWidget(ui::stat_card("Plays", now_plays_, page));
        v->addLayout(stats_row);

        auto* hint = intro_label(
            "Nowcast reads the current track over MPRIS, applies your metadata edits and "
            "publishes the result through Discord's local RPC interface. Transport buttons "
            "control the active player directly.");
        v->addWidget(hint);
        v->addStretch(1);
        refresh_now_playing();
        refresh_discord_pills();
        return panel_wrapper(page);
    }

    static QString fmt_time(qint64 ms) {
        if (ms < 0) ms = 0;
        const qint64 s = ms / 1000;
        return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
    }

    void refresh_now_playing() {
        if (!now_title_) return;
        const pipeline::PipelineMedia& pm = preview_media_;
        const media::Media& m = pm.media;
        const bool has = !m.is_empty();
        now_title_->setText(has ? (m.title.isEmpty() ? m.album : m.title) : "Nothing playing");
        now_artist_->setText(has ? m.artist : QString());
        now_artist_->setVisible(has && !m.artist.isEmpty());
        QString album_line;
        if (has && !m.album.isEmpty()) album_line = "Album · " + m.album;
        if (has && !m.album_artist.isEmpty() && m.album_artist != m.artist)
            album_line += (album_line.isEmpty() ? "" : "  ·  ") + QString("Album artist · ") + m.album_artist;
        now_album_->setText(album_line);
        now_album_->setVisible(!album_line.isEmpty());

        const QString player_name = pm.player.name.isEmpty() ? pm.player.id : pm.player.name;
        if (now_player_pill_) {
            now_player_pill_->setText(has && !player_name.isEmpty()
                                          ? player_name : QStringLiteral("No player"));
            repolish(now_player_pill_);
        }
        if (now_state_pill_) {
            if (!has) set_pill(now_state_pill_, "Idle", "pillOff");
            else if (m.playing) set_pill(now_state_pill_, "Playing", "pillOn");
            else set_pill(now_state_pill_, "Paused", "pill");
        }
        const bool can_control = has && player_control;
        if (now_prev_btn_) now_prev_btn_->setEnabled(can_control);
        if (now_next_btn_) now_next_btn_->setEnabled(can_control);
        if (now_play_btn_) {
            now_play_btn_->setEnabled(can_control);
            now_play_btn_->setText(m.playing ? "Pause" : "Play");
        }
        update_progress();
        refresh_now_stats();
    }

    void refresh_now_stats() {
        if (!stats_provider) return;
        const stats::Snapshot s = stats_provider();
        if (now_today_) now_today_->setText(ui::format_duration(s.today_ms));
        if (now_week_) now_week_->setText(ui::format_duration(s.week_ms));
        if (now_total_) now_total_->setText(ui::format_duration(s.total_ms));
        if (now_plays_) now_plays_->setText(QString::number(s.total_plays));
    }

    void update_progress() {
        const media::Media& m = preview_media_.media;
        if (!now_progress_) return;
        qint64 cur = 0, len = 0;
        if (m.length_ms && *m.length_ms > 0 && m.position_ms && *m.position_ms >= 0) {
            len = *m.length_ms;
            cur = *m.position_ms;
            if (m.playing) {
                const qint64 delta = QDateTime::currentMSecsSinceEpoch() - m.position_timestamp_ms;
                if (delta > 0 && delta < 60000) cur += qint64(delta * m.rate);
            }
            cur = qBound<qint64>(0, cur, len);
        }
        const int permille = len > 0 ? int(cur * 1000 / len) : 0;
        now_progress_->setValue(permille);
        now_pos_->setText(fmt_time(cur));
        now_len_->setText(len > 0 ? fmt_time(len) : "0:00");
        if (preview_bar_) {
            preview_bar_->setValue(permille);
            preview_bar_->setVisible(len > 0);
        }
    }

    void refresh_discord_pills() {
        const bool sharing = is_sharing ? is_sharing() : s_.discord_enabled();
        QString text;
        QString kind = "pill";
        if (!sharing) { text = "Sharing disabled"; kind = "pillOff"; }
        else if (discord_connected_) {
            text = discord_user_.isEmpty() ? "Connected to Discord"
                                           : "Connected as " + discord_user_;
            kind = "pillOn";
        } else {
            text = "Waiting for Discord";
        }
        set_pill(now_discord_pill_, text, kind);
        set_pill(discord_status_, text, kind);
        if (now_sharing_toggle_) {
            const QSignalBlocker block(now_sharing_toggle_);
            now_sharing_toggle_->setChecked(sharing);
        }
    }

    // ======================================================== covers
    void ensure_cover(const QString& url) {
        if (url == current_cover_url_) return;
        current_cover_url_ = url;
        if (url.isEmpty()) return;
        if (cover_cache_.contains(url)) return;
        QNetworkRequest req{QUrl(url)};
        req.setTransferTimeout(8000);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
        QNetworkReply* reply = nam_.get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply, url] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) return;
            QPixmap pm;
            if (!pm.loadFromData(reply->readAll())) return;
            if (cover_cache_.size() > 32) cover_cache_.clear();
            cover_cache_.insert(url, pm);
            if (url == current_cover_url_) refresh_cover_labels();
        });
    }

    QPixmap cover_pixmap(int size, int radius) const {
        if (!current_cover_url_.isEmpty() && cover_cache_.contains(current_cover_url_))
            return ui::rounded_pixmap(cover_cache_.value(current_cover_url_), size, radius);
        return ui::placeholder_cover(size, QColor(s_.accent_color()));
    }

    void refresh_cover_labels() {
        if (now_cover_) now_cover_->setPixmap(cover_pixmap(132, 12));
        if (preview_cover_) preview_cover_->setPixmap(cover_pixmap(60, 8));
    }

    // ====================================================== appearance
    QWidget* make_appearance_panel() {
        QWidget* page = make_page("Appearance",
            "Preview your status card and pick a theme.");
        auto* v = qobject_cast<QVBoxLayout*>(page->layout());

        // Discord-style preview
        preview_card_ = new QFrame(page);
        preview_card_->setObjectName("discordPreview");
        preview_card_->setStyleSheet(
            "#discordPreview { background-color: #232428; border: none; border-radius: 10px; }"
            "#discordPreview QLabel { background: transparent; color: #F2F3F5; }");
        auto* ph = new QHBoxLayout(preview_card_);
        ph->setContentsMargins(18, 16, 18, 16);
        ph->setSpacing(14);
        preview_cover_ = new QLabel(preview_card_);
        preview_cover_->setFixedSize(60, 60);
        ph->addWidget(preview_cover_);
        auto* pv = new QVBoxLayout();
        pv->setSpacing(1);
        preview_listening_ = new QLabel("LISTENING TO", preview_card_);
        preview_listening_->setStyleSheet(
            "color: #8FC2FF; font-size: 9px; font-weight: 700; letter-spacing: 0.6px;");
        preview_title_ = new QLabel("Nothing playing", preview_card_);
        preview_title_->setStyleSheet(
            "color: #F2F3F5; font-size: 14px; font-weight: 700;");
        preview_sub_ = new QLabel(QString(), preview_card_);
        preview_sub_->setStyleSheet("color: #B5B8C0; font-size: 11px;");
        pv->addWidget(preview_listening_);
        pv->addWidget(preview_title_);
        pv->addWidget(preview_sub_);
        ph->addLayout(pv, 1);
        auto* right = new QVBoxLayout();
        right->addStretch(1);
        preview_bar_ = new QProgressBar(preview_card_);
        preview_bar_->setFixedWidth(120);
        preview_bar_->setRange(0, 1000);
        preview_bar_->setValue(350);
        preview_bar_->setTextVisible(false);
        preview_bar_->setFixedHeight(4);
        preview_bar_->setStyleSheet(
            "QProgressBar { background-color: #3A3C42; border: none; border-radius: 2px; }"
            "QProgressBar::chunk { background-color: #8FC2FF; border-radius: 2px; }");
        right->addWidget(preview_bar_);
        right->addStretch(1);
        ph->addLayout(right);
        v->addWidget(preview_card_);

        // theme
        auto* theme_group = group("Theme");
        auto* tl = new QVBoxLayout(theme_group);
        tl->setSpacing(10);
        auto* theme_row = new QHBoxLayout();
        theme_row->setSpacing(8);
        theme_buttons_.clear();
        for (const auto& [key, label] : QVector<QPair<QString, QString>>{
                 {"system", "System"}, {"light", "Light"}, {"dark", "Dark"}}) {
            auto* b = new QPushButton(label, theme_group);
            b->setObjectName("seg");
            b->setCheckable(true);
            b->setProperty("themeKey", key);
            theme_row->addWidget(b);
            theme_buttons_.append({key, b});
            connect(b, &QPushButton::clicked, this, [this, key] {
                s_.set_ui_theme(key);
                s_.save();
                update_theme_buttons();
                emit settings_changed();
            });
        }
        theme_row->addStretch(1);
        tl->addLayout(theme_row);
        update_theme_buttons();

        auto* accent_row = new QHBoxLayout();
        accent_row->setSpacing(8);
        auto* accent_label = new QLabel("Accent color", theme_group);
        accent_label->setMinimumWidth(110);
        accent_row->addWidget(accent_label);
        accent_presets_ = {"#2F7CF6", "#5856D6", "#30B0C7", "#34C759",
                           "#FF9500", "#FF2D55", "#AF52DE", "#FF3B30"};
        const QString current = s_.accent_color().toUpper();
        for (const QString& hex : accent_presets_) {
            auto* sw = new QPushButton(theme_group);
            sw->setObjectName("swatch");
            sw->setCursor(Qt::PointingHandCursor);
            sw->setStyleSheet(QString("background-color: %1;").arg(hex));
            sw->setProperty("hex", hex);
            sw->setToolTip(hex);
            connect(sw, &QPushButton::clicked, this, [this, hex] {
                s_.set_accent_color(hex);
                s_.save();
                update_accent_swatches();
                emit settings_changed();
            });
            accent_row->addWidget(sw);
            accent_swatches_.append(sw);
        }
        auto* custom = new QPushButton("Custom…", theme_group);
        custom->setObjectName("mini");
        connect(custom, &QPushButton::clicked, this, [this] {
            const QColor c = QColorDialog::getColor(QColor(s_.accent_color()), this,
                                                    "Accent color");
            if (!c.isValid()) return;
            s_.set_accent_color(c.name());
            s_.save();
            update_accent_swatches();
            emit settings_changed();
        });
        accent_row->addWidget(custom);
        accent_row->addStretch(1);
        tl->addLayout(accent_row);
        update_accent_swatches();
        v->addWidget(theme_group);

        // display text
        auto* display = group("Display text");
        auto* form = new QFormLayout(display);
        form->setSpacing(10);
        auto* profile = new QComboBox(display);
        profile->addItem("Artist", "artist");
        profile->addItem("Song title", "title");
        profile->addItem("Player name", "player_name");
        profile->addItem("Music", "media_type");
        profile->setCurrentIndex(qMax(0, profile->findData(s_.profile_display_type())));
        connect(profile, &QComboBox::activated, this, [this](int index) {
            s_.set_profile_display_type(profile_combo_->itemData(index).toString());
            s_.save();
            emit settings_changed();
        });
        profile_combo_ = profile;
        form->addRow("Profile display text", profile);

        auto* single = new QCheckBox("Show the song title and artist on a single line", display);
        single->setChecked(s_.single_line_title_artist());
        connect(single, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_single_line_title_artist(on);
            s_.save();
            emit settings_changed();
        });
        form->addRow(single);

        auto* artist_pre = new QLineEdit(s_.artist_prefix(), display);
        artist_pre->setPlaceholderText("by");
        connect(artist_pre, &QLineEdit::textEdited, this, [this](const QString& t) {
            s_.set_artist_prefix(t);
            s_.save();
            emit settings_changed();
        });
        form->addRow("Prefix the artist name with", artist_pre);

        auto* image_text = new QComboBox(display);
        image_text->addItem("Album name", "album");
        image_text->addItem("Player name", "player");
        image_text->addItem("Hidden", "off");
        image_text->setCurrentIndex(qMax(0, image_text->findData(s_.image_text_type())));
        connect(image_text, &QComboBox::activated, this, [this, image_text](int index) {
            s_.set_image_text_type(image_text->itemData(index).toString());
            s_.save();
            emit settings_changed();
        });
        form->addRow("Line under the status", image_text);

        auto* album_pre = new QLineEdit(s_.album_prefix(), display);
        album_pre->setPlaceholderText("on");
        connect(album_pre, &QLineEdit::textEdited, this, [this](const QString& t) {
            s_.set_album_prefix(t);
            s_.save();
            emit settings_changed();
        });
        form->addRow("Prefix that line with", album_pre);

        auto* show_cover = new QCheckBox("Show the album cover in your Discord status", display);
        show_cover->setChecked(s_.show_cover_in_status());
        connect(show_cover, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_show_cover_in_status(on);
            s_.save();
            emit settings_changed();
        });
        form->addRow(show_cover);
        v->addWidget(display);

        // paused media
        auto* paused = group("Paused media");
        auto* pform = new QFormLayout(paused);
        pform->setSpacing(10);
        auto* show_paused = new QCheckBox("Show paused media in your status", paused);
        show_paused->setChecked(s_.show_paused_media());
        connect(show_paused, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_show_paused_media(on);
            s_.save();
            emit settings_changed();
        });
        pform->addRow(show_paused);
        auto* freeze = new QCheckBox("Freeze the progress bar for paused media", paused);
        freeze->setChecked(s_.freeze_paused_progress());
        connect(freeze, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_freeze_paused_progress(on);
            s_.save();
            emit settings_changed();
        });
        pform->addRow(freeze);
        auto* dur = new QSpinBox(paused);
        dur->setRange(0, 720);
        dur->setSuffix(" min");
        dur->setSpecialValueText("Forever");
        dur->setValue(s_.show_paused_media_duration());
        connect(dur, &QSpinBox::valueChanged, this, [this](int val) {
            s_.set_show_paused_media_duration(val);
            s_.save();
            emit settings_changed();
        });
        pform->addRow("Show paused media for", dur);
        v->addWidget(paused);

        v->addStretch(1);
        refresh_cover_labels();
        refresh_preview();
        return panel_wrapper(page);
    }

    void update_theme_buttons() {
        const QString cur = s_.ui_theme();
        for (auto& [key, btn] : theme_buttons_) {
            const QSignalBlocker block(btn);
            btn->setChecked(key == cur);
        }
    }

    void update_accent_swatches() {
        const QString cur = s_.accent_color().toUpper();
        for (QPushButton* sw : accent_swatches_) {
            sw->setProperty("selected", sw->property("hex").toString().toUpper() == cur);
            repolish(sw);
        }
    }

    void refresh_preview() {
        if (!preview_card_) return;
        const media::Media& m = preview_media_.media;
        const presence::FormattedPresence f = presence::format_presence(
            s_, m, preview_media_.album, QDateTime::currentSecsSinceEpoch());
        const QString target = f.status_display == "details" ? f.details : f.state;
        const QString listening = (f.listening ? "Listening to " : "Playing ")
                                  + (target.isEmpty() ? QString("…") : target);
        preview_listening_->setText(listening.toUpper());
        preview_title_->setText(f.details.isEmpty() ? "Nothing playing" : f.details);
        QString line2 = f.state;
        if (!f.large_image_text.isEmpty()) {
            line2 = line2.isEmpty() ? f.large_image_text
                                    : line2 + "  ·  " + f.large_image_text;
        }
        preview_sub_->setText(line2);
        preview_sub_->setVisible(!line2.isEmpty());
    }

    // ========================================================== discord
    QWidget* make_discord_panel() {
        QWidget* page = make_page("Discord",
            "Sharing your status with every Discord client running on this device.");
        auto* v = qobject_cast<QVBoxLayout*>(page->layout());

        auto* status_card = ui::card(page);
        auto* sl = new QHBoxLayout(status_card);
        sl->setContentsMargins(18, 14, 18, 14);
        auto* st = new QVBoxLayout();
        st->setSpacing(2);
        auto* st_title = new QLabel("Connection", status_card);
        st_title->setStyleSheet("font-weight: 600;");
        st->addWidget(st_title);
        discord_status_ = new QLabel("Checking Discord…", status_card);
        discord_status_->setObjectName("pill");
        discord_status_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        st->addWidget(discord_status_);
        sl->addLayout(st, 1);
        v->addWidget(status_card);
        refresh_discord_pills();

        auto* g = group("Sharing");
        auto* form = new QFormLayout(g);
        form->setSpacing(10);
        auto* enabled = new QCheckBox("Share media in your Discord status", g);
        enabled->setChecked(s_.discord_enabled());
        connect(enabled, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_discord_enabled(on);
            s_.save();
            if (set_sharing) set_sharing(on);
            refresh_discord_pills();
            emit settings_changed();
        });
        form->addRow(enabled);
        auto* listening = new QCheckBox("Use the \"Listening to\" activity type", g);
        listening->setChecked(s_.use_listening_activity_type());
        connect(listening, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_use_listening_activity_type(on);
            s_.save();
            emit settings_changed();
        });
        form->addRow(listening);
        v->addWidget(g);

        auto* g2 = group("Application");
        auto* form2 = new QFormLayout(g2);
        form2->setSpacing(10);
        auto* appid = new QLineEdit(s_.discord_application_id(), g2);
        connect(appid, &QLineEdit::editingFinished, this, [this, appid] {
            s_.set_custom_discord_application_id(appid->text().trimmed());
            s_.save();
            emit settings_changed();
        });
        form2->addRow("Application ID", appid);
        auto* hint = new QLabel(
            "The application ID determines the name and icon shown in your status. "
            "Leave the default to fall back to Nowcast's shared identity; well-known "
            "players use their own brand automatically.", g2);
        hint->setObjectName("muted");
        hint->setWordWrap(true);
        form2->addRow(hint);
        v->addWidget(g2);

        auto* g3 = group("Buttons");
        auto* form3 = new QFormLayout(g3);
        form3->setSpacing(10);
        auto* songbtn = new QCheckBox("Show a button that links to the song", g3);
        songbtn->setChecked(s_.show_song_link_button());
        connect(songbtn, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_show_song_link_button(on);
            s_.save();
            emit settings_changed();
        });
        form3->addRow(songbtn);
        auto* custom_text = new QLineEdit(s_.custom_button_text(), g3);
        custom_text->setPlaceholderText("Custom button text (optional)");
        auto* custom_url = new QLineEdit(s_.custom_button_url(), g3);
        custom_url->setPlaceholderText("https:// (optional)");
        auto apply_custom = [this, custom_text, custom_url] {
            s_.set_custom_button(custom_text->text(), custom_url->text());
            s_.save();
            emit settings_changed();
        };
        connect(custom_text, &QLineEdit::editingFinished, this, apply_custom);
        connect(custom_url, &QLineEdit::editingFinished, this, apply_custom);
        form3->addRow("Custom button", custom_text);
        form3->addRow("Custom button link", custom_url);
        v->addWidget(g3);
        v->addStretch(1);
        return panel_wrapper(page);
    }

    // ========================================================== players
    QWidget* make_players_panel() {
        QWidget* page = make_page("Players",
            "Pick which players are shared and how they are named. Names and icons come "
            "from the public media-players database.");
        auto* v = qobject_cast<QVBoxLayout*>(page->layout());

        players_search_ = new QLineEdit(page);
        players_search_->setPlaceholderText("Search players…");
        players_search_->setClearButtonEnabled(true);
        connect(players_search_, &QLineEdit::textChanged, this, [this] { rebuild_players_list(); });
        v->addWidget(players_search_);

        players_panel_ = new QWidget(page);
        players_list_layout_ = new QVBoxLayout(players_panel_);
        players_list_layout_->setContentsMargins(0, 0, 0, 0);
        players_list_layout_->setSpacing(10);
        v->addWidget(players_panel_);
        v->addStretch(1);
        rebuild_players_list();
        return panel_wrapper(page);
    }

    void rebuild_players_list() {
        if (!players_list_layout_) return;
        clear_layout(players_list_layout_);
        const QString filter = players_search_ ? players_search_->text().trimmed() : QString();
        auto matches = [&filter](const QString& id, const QString& name) {
            return filter.isEmpty() || id.contains(filter, Qt::CaseInsensitive)
                   || name.contains(filter, Qt::CaseInsensitive);
        };
        int shown = 0;
        QSet<QString> seen;
        for (auto it = last_players_.begin(); it != last_players_.end(); ++it) {
            const media::PlayerInfo info = it.value().first;
            const media::Media& m = it.value().second;
            const QString id = info.id.isEmpty() ? it.key() : info.id;
            if (seen.contains(id)) continue;
            seen.insert(id);
            const QString name = info.name.isEmpty() ? id : info.name;
            if (!matches(id, name)) continue;
            ++shown;
            auto* card = ui::card(players_panel_);
            auto* cv = new QVBoxLayout(card);
            cv->setContentsMargins(14, 12, 14, 12);
            cv->setSpacing(8);
            auto* row = new QHBoxLayout();
            row->setSpacing(12);
            auto* icon = new QLabel(card);
            icon->setFixedSize(34, 34);
            icon->setAlignment(Qt::AlignCenter);
            const QString icon_path = player_icon_path ? player_icon_path(id) : QString();
            if (!icon_path.isEmpty())
                icon->setPixmap(ui::rounded_pixmap(QPixmap(icon_path), 34, 8));
            else
                icon->setPixmap(ui::placeholder_cover(34, QColor(s_.accent_color())));
            row->addWidget(icon);
            auto* titles = new QVBoxLayout();
            titles->setSpacing(0);
            auto* name_label = new QLabel(name, card);
            name_label->setStyleSheet("font-weight: 600; font-size: 11pt;");
            titles->addWidget(name_label);
            QString sub = id;
            if (!m.is_empty()) sub += "  ·  " + m.title + (m.artist.isEmpty() ? "" : " by " + m.artist);
            auto* sub_label = new QLabel(sub, card);
            sub_label->setObjectName("muted");
            titles->addWidget(sub_label);
            row->addLayout(titles, 1);
            auto* toggle = new ui::ToggleSwitch(card);
            toggle->setChecked(s_.player_enabled(id));
            connect(toggle, &QAbstractButton::toggled, this, [this, id](bool on) {
                s_.set_player_enabled(id, on);
                s_.save();
                emit settings_changed();
            });
            row->addWidget(toggle, 0, Qt::AlignVCenter);
            cv->addLayout(row);

            auto* display = new QLineEdit(s_.player_display_name(id), card);
            display->setPlaceholderText("Display as " + name);
            connect(display, &QLineEdit::textEdited, this, [this, id](const QString& text) {
                s_.set_player_display_name(id, text);
                s_.save();
                emit settings_changed();
            });
            cv->addWidget(display);
            players_list_layout_->addWidget(card);
        }
        if (shown == 0) {
            auto* empty = new QLabel(
                filter.isEmpty()
                    ? "No media players detected yet.\nPlay something in any MPRIS player and it will appear here."
                    : "No players match your search.", players_panel_);
            empty->setObjectName("muted");
            empty->setAlignment(Qt::AlignCenter);
            empty->setWordWrap(true);
            empty->setMinimumHeight(80);
            players_list_layout_->addWidget(empty);
        }
    }

    // ========================================================= metadata
    QWidget* make_metadata_panel() {
        QWidget* page = make_page("Metadata",
            "Presets that clean up song metadata: filters for broken data and ads, "
            "repairs, and name replacements. Flip any switch to turn a preset on or off.");
        auto* v = qobject_cast<QVBoxLayout*>(page->layout());

        struct Category { edits::Kind kind; const char* title; };
        const Category categories[] = {
            {edits::Kind::RawFilter, "Filters"},
            {edits::Kind::Repair, "Repairs"},
            {edits::Kind::Recommended, "Recommended"},
            {edits::Kind::Optional, "Optional replacements"},
        };
        const QString platform = edits::platform_name();
        for (const auto& cat : categories) {
            QGroupBox* box = nullptr;
            QFormLayout* layout = nullptr;
            for (const edits::Edit& e : edits::PresetCatalog::embedded().edits()) {
                if (e.kind != cat.kind) continue;
                if (!e.platform.isEmpty() && e.platform != platform) continue;
                if (!box) {
                    box = group(cat.title, page);
                    layout = new QFormLayout(box);
                }
                int same_name = 0;
                for (const edits::Edit& other : edits::PresetCatalog::embedded().edits())
                    if (other.kind == e.kind && other.name == e.name) ++same_name;
                const QString label = (same_name > 1 && !e.player.isEmpty())
                    ? QStringLiteral("%1 (%2)").arg(e.name, e.player) : e.name;
                auto* cb = new QCheckBox(label, box);
                cb->setChecked(s_.edit_enabled(e.id, e.kind != edits::Kind::Optional));
                QString tip = e.description;
                if (!e.example.isEmpty()) {
                    QStringList parts;
                    const QJsonObject ex = e.example;
                    for (auto it = ex.begin(); it != ex.end(); ++it)
                        parts << it.key() + ": " + it.value().toVariant().toString();
                    if (!parts.isEmpty()) tip += "\n\nExample: " + parts.join(", ");
                }
                cb->setToolTip(tip);
                connect(cb, &QCheckBox::toggled, this, [this, e](bool on) {
                    s_.set_edit_enabled(e.id, on, e.kind != edits::Kind::Optional);
                    s_.save();
                    emit settings_changed();
                });
                layout->addRow(cb);
            }
            if (box) v->addWidget(box);
        }

        auto* g3 = group("Custom edits", page);
        auto* g3form = new QFormLayout(g3);
        const QJsonArray rules = s_.custom_edits();
        for (int i = 0; i < rules.size(); ++i) {
            const QJsonObject r = rules.at(i).toObject();
            auto* row = new QWidget(g3);
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 0, 0, 0);
            auto* attr = new QComboBox(row);
            for (const QString& a : edits::attribute_names()) attr->addItem(a);
            attr->setCurrentText(r.value("attribute").toString());
            auto* search = new QLineEdit(r.value("search").toString(), row);
            search->setPlaceholderText("search (regex)");
            auto* replace = new QLineEdit(r.value("replace").toString(), row);
            replace->setPlaceholderText("replace with");
            auto* del = new QPushButton("Remove", row);
            h->addWidget(attr); h->addWidget(search, 1); h->addWidget(replace, 1); h->addWidget(del);
            auto persist_field = [this](int i, const QString& key, const QString& value) {
                QJsonArray arr = s_.custom_edits();
                QJsonObject rr = arr.at(i).toObject();
                rr[key] = value;
                arr[i] = rr;
                s_.set_custom_edits(arr);
                s_.save();
                emit settings_changed();
            };
            connect(attr, &QComboBox::activated, this, [attr, persist_field, i] {
                persist_field(i, "attribute", attr->currentText());
            });
            connect(search, &QLineEdit::editingFinished, this, [i, search, persist_field] {
                persist_field(i, "search", search->text());
            });
            connect(replace, &QLineEdit::editingFinished, this, [i, replace, persist_field] {
                persist_field(i, "replace", replace->text());
            });
            connect(del, &QPushButton::clicked, this, [this, i] {
                QJsonArray arr = s_.custom_edits();
                arr.removeAt(i);
                s_.set_custom_edits(arr);
                s_.save();
                emit settings_changed();
                refresh_metadata_panel();
            });
            g3form->addRow(row);
        }
        auto* add = new QPushButton("Add rule", g3);
        connect(add, &QPushButton::clicked, this, [this] {
            QJsonArray arr = s_.custom_edits();
            QJsonObject r;
            r["attribute"] = "title";
            r["search"] = "";
            r["replace"] = "";
            arr.append(r);
            s_.set_custom_edits(arr);
            s_.save();
            emit settings_changed();
            refresh_metadata_panel();
        });
        g3form->addRow(add);
        v->addWidget(g3);

        // test box
        auto* test_group = group("Test edits", page);
        auto* tg = new QVBoxLayout(test_group);
        tg->setSpacing(8);
        auto* inputs = new QHBoxLayout();
        inputs->setSpacing(8);
        met_title_ = new QLineEdit(test_group);
        met_title_->setPlaceholderText("Title");
        met_artist_ = new QLineEdit(test_group);
        met_artist_->setPlaceholderText("Artist");
        met_album_ = new QLineEdit(test_group);
        met_album_->setPlaceholderText("Album");
        met_player_ = new QComboBox(test_group);
        for (const char* p : {"apple-music", "spotify", "tidal", "deezer", "generic"})
            met_player_->addItem(p);
        auto* run = new QPushButton("Test", test_group);
        inputs->addWidget(met_title_, 2);
        inputs->addWidget(met_artist_, 2);
        inputs->addWidget(met_album_, 2);
        inputs->addWidget(met_player_, 1);
        inputs->addWidget(run);
        tg->addLayout(inputs);
        met_result_ = new QLabel("Enter sample metadata and press Test to see what gets shared.", test_group);
        met_result_->setObjectName("muted");
        met_result_->setWordWrap(true);
        tg->addWidget(met_result_);
        connect(run, &QPushButton::clicked, this, &SettingsWindow::run_metadata_test);
        v->addWidget(test_group);

        v->addStretch(1);
        return panel_wrapper(page);
    }

    void run_metadata_test() {
        media::Media m;
        m.title = met_title_->text();
        m.artist = met_artist_->text();
        m.album = met_album_->text();
        media::PlayerInfo player;
        player.id = met_player_->currentText();
        player.name = player.id;
        player.enabled = true;
        m.player_id = player.id;
        m.player_name = player.name;
        pipeline::PipelineMedia pm{player, m, {}};
        if (!pipeline::passes_filters(pm, s_)) {
            met_result_->setText("Filtered out. This media would not be shared.");
            return;
        }
        pipeline::apply_preset_edits(pm, s_);
        pipeline::apply_custom_edits(pm, s_);
        met_result_->setText(QString("Shared as:\nTitle: %1\nArtist: %2\nAlbum: %3")
                                 .arg(pm.media.title, pm.media.artist, pm.media.album));
    }

    void refresh_metadata_panel() {
        const int row = sidebar_->currentRow();
        QWidget* meta = make_metadata_panel();
        for (int i = 0; i < stack_->count(); ++i) {
            if (sidebar_->item(i)->data(Qt::UserRole).toString() == "metadata") {
                QWidget* old = stack_->widget(i);
                stack_->removeWidget(old);
                stack_->insertWidget(i, meta);
                old->deleteLater();
                break;
            }
        }
        sidebar_->setCurrentRow(row);
    }

    // ========================================================= services
    QWidget* make_services_panel() {
        QWidget* page = make_page("Services",
            "Music APIs for album covers and song links. Spotify and TIDAL need your "
            "own developer credentials.");
        auto* v = qobject_cast<QVBoxLayout*>(page->layout());

        auto* g = group("Album covers", page);
        auto* form = new QFormLayout(g);
        form->setSpacing(10);
        auto* covers = new QCheckBox("Get album cover images", g);
        covers->setChecked(s_.get_album_covers());
        connect(covers, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_get_album_covers(on);
            s_.save();
            emit settings_changed();
        });
        form->addRow(covers);
        auto* size = new QComboBox(g);
        for (int sz : {56, 200, 500, 1000})
            size->addItem(QString::number(sz) + " × " + QString::number(sz), sz);
        size->setCurrentIndex(qMax(0, size->findData(s_.preferred_album_cover_size())));
        connect(size, &QComboBox::activated, this, [this](int index) {
            s_.set_preferred_album_cover_size(size_combo_->itemData(index).toInt());
            s_.save();
            emit settings_changed();
        });
        size_combo_ = size;
        form->addRow("Album cover size", size);
        v->addWidget(g);

        auto* g2 = group("Music APIs", page);
        auto* form2 = new QFormLayout(g2);
        form2->setSpacing(10);
        auto* deezer = new QCheckBox("Use the Deezer API", g2);
        deezer->setChecked(s_.use_deezer_api());
        connect(deezer, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_use_deezer_api(on);
            s_.save();
            emit settings_changed();
        });
        form2->addRow(deezer);
        auto* itunes = new QCheckBox("Use the iTunes API", g2);
        itunes->setChecked(s_.use_itunes_api());
        connect(itunes, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_use_itunes_api(on);
            s_.save();
            emit settings_changed();
        });
        form2->addRow(itunes);
        auto* spotify = new QCheckBox("Use the Spotify API (requires your own API credentials)", g2);
        spotify->setChecked(s_.use_spotify_api());
        connect(spotify, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_use_spotify_api(on);
            s_.save();
            emit settings_changed();
        });
        form2->addRow(spotify);
        auto* spotify_id = new QLineEdit(s_.spotify_client_id(), g2);
        auto* spotify_secret = new QLineEdit(s_.spotify_client_secret(), g2);
        spotify_secret->setEchoMode(QLineEdit::Password);
        spotify_id->setPlaceholderText("Client ID");
        spotify_secret->setPlaceholderText("Client secret");
        auto apply_spotify = [this, spotify_id, spotify_secret] {
            s_.set_spotify_api_credentials(spotify_id->text().trimmed(),
                                           spotify_secret->text().trimmed());
            s_.save();
            emit settings_changed();
        };
        connect(spotify_id, &QLineEdit::editingFinished, this, apply_spotify);
        connect(spotify_secret, &QLineEdit::editingFinished, this, apply_spotify);
        form2->addRow("Spotify credentials", spotify_id);
        form2->addRow("", spotify_secret);
        auto* tidal = new QCheckBox("Use the TIDAL API (requires your own API credentials)", g2);
        tidal->setChecked(s_.use_tidal_api());
        connect(tidal, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_use_tidal_api(on);
            s_.save();
            emit settings_changed();
        });
        form2->addRow(tidal);
        auto* tidal_id = new QLineEdit(s_.tidal_client_id(), g2);
        auto* tidal_secret = new QLineEdit(s_.tidal_client_secret(), g2);
        tidal_secret->setEchoMode(QLineEdit::Password);
        tidal_id->setPlaceholderText("Client ID");
        tidal_secret->setPlaceholderText("Client secret");
        auto apply_tidal = [this, tidal_id, tidal_secret] {
            s_.set_tidal_api_credentials(tidal_id->text().trimmed(),
                                         tidal_secret->text().trimmed());
            s_.save();
            emit settings_changed();
        };
        connect(tidal_id, &QLineEdit::editingFinished, this, apply_tidal);
        connect(tidal_secret, &QLineEdit::editingFinished, this, apply_tidal);
        form2->addRow("TIDAL credentials", tidal_id);
        form2->addRow("", tidal_secret);
        v->addWidget(g2);

        auto* g3 = group("Cover proxy", page);
        auto* form3 = new QFormLayout(g3);
        form3->setSpacing(10);
        auto* upload = new QCheckBox("Upload cover images from media players", g3);
        upload->setChecked(s_.upload_local_covers());
        connect(upload, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_upload_local_covers(on);
            s_.save();
            emit settings_changed();
        });
        form3->addRow(upload);
        auto* proxy = new QLineEdit(s_.custom_cover_proxy(), g3);
        proxy->setPlaceholderText("wss://… (default)");
        connect(proxy, &QLineEdit::editingFinished, this, [this, proxy] {
            s_.set_custom_cover_proxy(proxy->text().trimmed());
            s_.save();
            emit settings_changed();
        });
        form3->addRow("Custom cover proxy server", proxy);
        auto* proxy_auth = new QLineEdit(s_.custom_cover_proxy_auth(), g3);
        proxy_auth->setPlaceholderText("user:password (self-hosted servers)");
        connect(proxy_auth, &QLineEdit::editingFinished, this, [this, proxy_auth] {
            s_.set_custom_cover_proxy_auth(proxy_auth->text().trimmed());
            s_.save();
            emit settings_changed();
        });
        form3->addRow("Proxy authentication", proxy_auth);
        auto* proxy_hint = new QLabel(
            "Local cover images are uploaded to a loon-compatible proxy so Discord can "
            "display them. You can host your own server; remote http(s) art is passed through.",
            g3);
        proxy_hint->setObjectName("muted");
        proxy_hint->setWordWrap(true);
        form3->addRow(proxy_hint);
        v->addWidget(g3);
        v->addStretch(1);
        return panel_wrapper(page);
    }

    // ======================================================== statistics
    QWidget* make_statistics_panel() {
        QWidget* page = make_page("Statistics",
            "Listening history tracked on this device. Nothing is uploaded.");
        auto* v = qobject_cast<QVBoxLayout*>(page->layout());

        auto* row = new QHBoxLayout();
        row->setSpacing(12);
        row->addWidget(ui::stat_card("Today", stat_today_, page));
        row->addWidget(ui::stat_card("This week", stat_week_, page));
        row->addWidget(ui::stat_card("All time", stat_total_, page));
        row->addWidget(ui::stat_card("Plays", stat_plays_, page));
        v->addLayout(row);

        auto* chart_card = ui::card(page);
        auto* cv = new QVBoxLayout(chart_card);
        cv->setContentsMargins(18, 14, 18, 14);
        cv->setSpacing(6);
        auto* chart_title = new QLabel("Last 14 days", chart_card);
        chart_title->setStyleSheet("font-weight: 600;");
        cv->addWidget(chart_title);
        chart_ = new ActivityChart(chart_card);
        cv->addWidget(chart_);
        v->addWidget(chart_card);

        auto* artists_card = ui::card(page);
        stat_artists_layout_ = new QVBoxLayout(artists_card);
        stat_artists_layout_->setContentsMargins(18, 14, 18, 14);
        stat_artists_layout_->setSpacing(8);
        auto* at = new QLabel("Top artists", artists_card);
        at->setStyleSheet("font-weight: 600;");
        stat_artists_layout_->addWidget(at);
        stat_artists_body_ = new QVBoxLayout();
        stat_artists_body_->setSpacing(8);
        stat_artists_layout_->addLayout(stat_artists_body_);
        v->addWidget(artists_card);

        auto* tracks_card = ui::card(page);
        stat_tracks_layout_ = new QVBoxLayout(tracks_card);
        stat_tracks_layout_->setContentsMargins(18, 14, 18, 14);
        stat_tracks_layout_->setSpacing(8);
        auto* tt = new QLabel("Top tracks", tracks_card);
        tt->setStyleSheet("font-weight: 600;");
        stat_tracks_layout_->addWidget(tt);
        stat_tracks_body_ = new QVBoxLayout();
        stat_tracks_body_->setSpacing(8);
        stat_tracks_layout_->addLayout(stat_tracks_body_);
        v->addWidget(tracks_card);

        auto* clear = new QPushButton("Clear statistics", page);
        clear->setObjectName("danger");
        clear->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        connect(clear, &QPushButton::clicked, this, [this] {
            if (QMessageBox::question(this, "Clear statistics",
                    "Delete all locally stored listening statistics? This cannot be undone.")
                != QMessageBox::Yes) return;
            if (clear_stats) clear_stats();
            refresh_statistics();
            refresh_now_stats();
        });
        v->addWidget(clear);
        v->addStretch(1);
        refresh_statistics();
        return panel_wrapper(page);
    }

    void refresh_statistics() {
        if (!chart_ || !stats_provider) return;
        const stats::Snapshot s = stats_provider();
        stat_today_->setText(ui::format_duration(s.today_ms));
        stat_week_->setText(ui::format_duration(s.week_ms));
        stat_total_->setText(ui::format_duration(s.total_ms));
        stat_plays_->setText(QString::number(s.total_plays));
        const QColor accent(s_.accent_color());
        chart_->set_theme(accent.name(), ui::theme::palette(
            ui::theme::theme_from_setting(s_.ui_theme()),
            ui::theme::system_is_dark(), accent.name()).dark);
        chart_->set_data(s.recent_days);

        clear_layout(stat_artists_body_);
        const qint64 top_artist_ms = s.top_artists.isEmpty() ? 0 : s.top_artists.first().ms;
        if (s.top_artists.isEmpty()) {
            auto* none = new QLabel("No listening time recorded yet.", stat_artists_layout_->parentWidget());
            none->setObjectName("muted");
            stat_artists_body_->addWidget(none);
        } else {
            int rank = 0;
            for (const stats::Entry& e : s.top_artists) {
                ++rank;
                auto* row = new QWidget(stat_artists_layout_->parentWidget());
                auto* rv = new QVBoxLayout(row);
                rv->setContentsMargins(0, 0, 0, 0);
                rv->setSpacing(3);
                auto* line = new QHBoxLayout();
                auto* name = new QLabel(QStringLiteral("%1.  %2").arg(rank).arg(e.artist), row);
                auto* dur = new QLabel(ui::format_duration(e.ms), row);
                dur->setObjectName("muted");
                line->addWidget(name, 1);
                line->addWidget(dur);
                rv->addLayout(line);
                auto* bar = new QProgressBar(row);
                bar->setObjectName("trackProgress");
                bar->setTextVisible(false);
                bar->setRange(0, 1000);
                bar->setValue(top_artist_ms > 0 ? int(e.ms * 1000 / top_artist_ms) : 0);
                rv->addWidget(bar);
                stat_artists_body_->addWidget(row);
            }
        }

        clear_layout(stat_tracks_body_);
        if (s.top_tracks.isEmpty()) {
            auto* none = new QLabel("No tracks yet.", stat_tracks_layout_->parentWidget());
            none->setObjectName("muted");
            stat_tracks_body_->addWidget(none);
        } else {
            for (const stats::Entry& e : s.top_tracks) {
                auto* line = new QHBoxLayout();
                auto* left = new QVBoxLayout();
                left->setSpacing(0);
                auto* title = new QLabel(e.title, stat_tracks_layout_->parentWidget());
                title->setStyleSheet("font-weight: 600;");
                left->addWidget(title);
                auto* artist = new QLabel(e.artist, stat_tracks_layout_->parentWidget());
                artist->setObjectName("muted");
                left->addWidget(artist);
                line->addLayout(left, 1);
                auto* right = new QLabel(QStringLiteral("%1  ·  %2 play%3")
                                              .arg(ui::format_duration(e.ms))
                                              .arg(e.plays)
                                              .arg(e.plays == 1 ? "" : "s"),
                                          stat_tracks_layout_->parentWidget());
                right->setObjectName("muted");
                line->addWidget(right, 0, Qt::AlignRight);
                stat_tracks_body_->addLayout(line);
            }
        }
    }

    // =========================================================== general
    QWidget* make_general_panel() {
        QWidget* page = make_page("General", "Basic app behaviour.");
        auto* v = qobject_cast<QVBoxLayout*>(page->layout());

        auto* g = group("Application", page);
        auto* form = new QFormLayout(g);
        form->setSpacing(10);
        auto* open_again = new QCheckBox("Open the settings when the app is launched again", g);
        open_again->setChecked(s_.open_settings_when_launched_again());
        connect(open_again, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_open_settings_when_launched_again(on);
            s_.save();
        });
        form->addRow(open_again);
        auto* remember = new QCheckBox("Always open the last used settings category", g);
        remember->setChecked(s_.remember_last_opened_settings_panel());
        connect(remember, &QCheckBox::toggled, this, [this](bool on) {
            QJsonObject o = s_.sub("general");
            o["remember_last_opened_settings_panel"] = on;
            s_.set_sub("general", o);
            s_.save();
        });
        form->addRow(remember);
        auto* check_row = new QHBoxLayout();
        check_row->setSpacing(10);
        auto* check = new QPushButton("Check for updates", g);
        check->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        connect(check, &QPushButton::clicked, this, &SettingsWindow::update_check_requested);
        check_row->addWidget(check);
        update_status_ = new QLabel(QStringLiteral("Version %1").arg(brand::version()), g);
        update_status_->setObjectName("muted");
        check_row->addWidget(update_status_);
        check_row->addStretch(1);
        form->addRow(check_row);
        v->addWidget(g);

        auto* g2 = group("News", page);
        auto* form2 = new QFormLayout(g2);
        auto* news = new QCheckBox("Show news popups from the developer", g2);
        news->setChecked(s_.show_news_popups());
        connect(news, &QCheckBox::toggled, this, [this](bool on) {
            QJsonObject o = s_.sub("general");
            o["show_news_popups"] = on;
            s_.set_sub("general", o);
            s_.save();
        });
        form2->addRow(news);
        v->addWidget(g2);
        v->addStretch(1);
        return panel_wrapper(page);
    }

    // ========================================================== advanced
    QWidget* make_advanced_panel() {
        QWidget* page = make_page("Advanced", "Rate limits, the local API and config files.");
        auto* v = qobject_cast<QVBoxLayout*>(page->layout());

        auto* g = group("Presence updates", page);
        auto* form = new QFormLayout(g);
        form->setSpacing(10);
        auto* limiter = new QSpinBox(g);
        limiter->setRange(2000, 60000);
        limiter->setSingleStep(1000);
        limiter->setSuffix(" ms");
        limiter->setValue(s_.presence_update_limiter_time_frame());
        connect(limiter, &QSpinBox::valueChanged, this, [this](int val) {
            s_.set_presence_update_limiter_time_frame(val);
            s_.save();
            emit settings_changed();
        });
        form->addRow("Time frame", limiter);
        auto* count = new QSpinBox(g);
        count->setRange(1, 50);
        count->setValue(s_.presence_update_limiter_count());
        connect(count, &QSpinBox::valueChanged, this, [this](int val) {
            s_.set_presence_update_limiter_count(val);
            s_.save();
            emit settings_changed();
        });
        form->addRow("Maximum updates per time frame", count);
        auto* limiter_hint = new QLabel(
            "Discord allows a limited number of status updates per minute. The latest "
            "track state is queued and flushed as soon as the limiter allows.", g);
        limiter_hint->setObjectName("muted");
        limiter_hint->setWordWrap(true);
        form->addRow(limiter_hint);
        v->addWidget(g);

        auto* api = group("Local API", page);
        auto* aform = new QFormLayout(api);
        aform->setSpacing(10);
        auto* api_enabled = new QCheckBox("Enable the local HTTP API (applies after restart)", api);
        api_enabled->setChecked(s_.local_api_enabled());
        connect(api_enabled, &QCheckBox::toggled, this, [this](bool on) {
            s_.set_local_api_enabled(on);
            s_.save();
        });
        aform->addRow(api_enabled);
        QString port_text = "Not running";
        QFile pf(settings::config_dir() + "/port.txt");
        if (pf.open(QIODevice::ReadOnly)) port_text = "Listening on 127.0.0.1:" + QString::fromUtf8(pf.readAll()).trimmed();
        auto* api_label = new QLabel(
            "Used for single-instance hand-off and status reporting (/ping, /status, "
            "/_internal/show_on_launch, /_internal/open_settings). " + port_text, api);
        api_label->setObjectName("muted");
        api_label->setWordWrap(true);
        aform->addRow(api_label);
        v->addWidget(api);

        auto* files = group("Configuration", page);
        auto* fl = new QHBoxLayout(files);
        fl->setSpacing(10);
        auto* path_label = new QLabel(settings::config_dir(), files);
        path_label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        path_label->setObjectName("muted");
        fl->addWidget(path_label, 1);
        auto* open_btn = new QPushButton("Open folder", files);
        connect(open_btn, &QPushButton::clicked, this, [] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(settings::config_dir()));
        });
        fl->addWidget(open_btn);
        v->addWidget(files);
        v->addStretch(1);
        return panel_wrapper(page);
    }

    // ========================================================== language
    QWidget* make_language_panel() {
        QWidget* page = make_page("Language", "Language used by the app.");
        auto* v = qobject_cast<QVBoxLayout*>(page->layout());
        auto* g = group("Language / English", page);
        auto* form = new QFormLayout(g);
        auto* combo = new QComboBox(g);
        combo->addItem("System language", "system");
        for (const auto& lang : i18n_.languages())
            combo->addItem(lang.native, lang.code);
        combo->setCurrentIndex(qMax(0, combo->findData(s_.language())));
        connect(combo, &QComboBox::activated, this, [this](int index) {
            const QString code = language_combo_->itemData(index).toString();
            s_.set_language(code);
            s_.save();
            emit language_changed(code);
        });
        language_combo_ = combo;
        form->addRow(combo);
        auto* hint = new QLabel(
            "35 languages from the original's MIT-licensed translation repository are built in. "
            "Newly opened windows pick up the change.", g);
        hint->setObjectName("muted");
        hint->setWordWrap(true);
        form->addRow(hint);
        v->addWidget(g);
        v->addStretch(1);
        return panel_wrapper(page);
    }

    // ============================================================= about
    QWidget* make_about_panel() {
        QWidget* page = make_page("About", brand::tagline());
        auto* v = qobject_cast<QVBoxLayout*>(page->layout());

        auto* hero = new QFrame(page);
        hero->setObjectName("heroCard");
        auto* h = new QHBoxLayout(hero);
        h->setContentsMargins(22, 20, 22, 20);
        h->setSpacing(16);
        auto* logo = new QLabel(hero);
        logo->setPixmap(QIcon(":/icons/app-icon.png").pixmap(64, 64));
        h->addWidget(logo);
        auto* hv = new QVBoxLayout();
        hv->setSpacing(2);
        auto* name = new QLabel(brand::name(), hero);
        name->setStyleSheet("font-size: 22pt; font-weight: 700; letter-spacing: -0.4px;");
        hv->addWidget(name);
        auto* ver = new QLabel("Version " + brand::version() + "  ·  MIT licence", hero);
        ver->setObjectName("muted");
        hv->addWidget(ver);
        auto* desc = new QLabel(
            "Shows what you're listening to on your Discord profile. Nowcast watches "
            "MPRIS media players, tidies up metadata with configurable presets, fetches "
            "album art from public music APIs and publishes a customizable presence "
            "through Discord's local RPC interface.", hero);
        desc->setWordWrap(true);
        desc->setObjectName("muted");
        hv->addWidget(desc);
        h->addLayout(hv, 1);
        v->addWidget(hero);

        auto* links = new QHBoxLayout();
        links->setSpacing(8);
        auto* repo = new QPushButton("GitHub repository", page);
        repo->setObjectName("primary");
        connect(repo, &QPushButton::clicked, this, [] {
            QDesktopServices::openUrl(QUrl(brand::repoUrl()));
        });
        links->addWidget(repo);
        auto* config = new QPushButton("Open config folder", page);
        connect(config, &QPushButton::clicked, this, [] {
            QDesktopServices::openUrl(QUrl::fromLocalFile(settings::config_dir()));
        });
        links->addWidget(config);
        links->addStretch(1);
        v->addLayout(links);

        auto* credits = group("Credits & licences", page);
        auto* cv = new QVBoxLayout(credits);
        cv->setSpacing(6);
        auto* text = new QLabel(
            "Nowcast is free software under the MIT licence.\n\n"
            "• Player identifiers: music-presence/media-players (MIT)\n"
            "• Interface translations: music-presence/translations (MIT)\n"
            "• Discord RPC: ungive/discord-rpc fork (MIT), rapidjson (MIT)\n"
            "• Local HTTP server: cpp-httplib (MIT)\n"
            "• Application framework: Qt 6 (LGPLv3)\n\n"
            "Not affiliated with Music Presence, Discord, or any listed music service.",
            credits);
        text->setObjectName("muted");
        text->setWordWrap(true);
        cv->addWidget(text);
        v->addWidget(credits);
        v->addStretch(1);
        return panel_wrapper(page);
    }

    // ============================================================== tick
    void on_ui_tick() {
        if (!isVisible()) return;
        update_progress();
        if (++stats_tick_ % 2 == 0) {
            refresh_now_stats();
            const QString cur = sidebar_->currentItem()
                ? sidebar_->currentItem()->data(Qt::UserRole).toString() : QString();
            if (cur == "statistics") refresh_statistics();
        }
        if (stats_tick_ % 5 == 0) refresh_discord_pills();
    }

    // ============================================================= state
    settings::SettingsManager& s_;
    ui::TranslationService i18n_;
    QListWidget* sidebar_ = nullptr;
    QStackedWidget* stack_ = nullptr;

    // now playing
    QLabel* now_cover_ = nullptr;
    QLabel* now_title_ = nullptr;
    QLabel* now_artist_ = nullptr;
    QLabel* now_album_ = nullptr;
    QLabel* now_player_pill_ = nullptr;
    QLabel* now_state_pill_ = nullptr;
    QProgressBar* now_progress_ = nullptr;
    QLabel* now_pos_ = nullptr;
    QLabel* now_len_ = nullptr;
    QPushButton* now_prev_btn_ = nullptr;
    QPushButton* now_play_btn_ = nullptr;
    QPushButton* now_next_btn_ = nullptr;
    ui::ToggleSwitch* now_sharing_toggle_ = nullptr;
    QLabel* now_discord_pill_ = nullptr;
    QLabel* now_today_ = nullptr;
    QLabel* now_week_ = nullptr;
    QLabel* now_total_ = nullptr;
    QLabel* now_plays_ = nullptr;

    // appearance / preview
    QFrame* preview_card_ = nullptr;
    QLabel* preview_cover_ = nullptr;
    QLabel* preview_listening_ = nullptr;
    QLabel* preview_title_ = nullptr;
    QLabel* preview_sub_ = nullptr;
    QProgressBar* preview_bar_ = nullptr;
    QComboBox* profile_combo_ = nullptr;
    QComboBox* size_combo_ = nullptr;
    QComboBox* language_combo_ = nullptr;
    QVector<QPair<QString, QPushButton*>> theme_buttons_;
    QVector<QPushButton*> accent_swatches_;
    QStringList accent_presets_;

    // general
    QLabel* update_status_ = nullptr;

    // discord
    QLabel* discord_status_ = nullptr;
    bool discord_connected_ = false;
    QString discord_user_;

    // players
    QWidget* players_panel_ = nullptr;
    QVBoxLayout* players_list_layout_ = nullptr;
    QLineEdit* players_search_ = nullptr;
    QMap<QString, QPair<media::PlayerInfo, media::Media>> last_players_;

    // metadata test
    QLineEdit* met_title_ = nullptr;
    QLineEdit* met_artist_ = nullptr;
    QLineEdit* met_album_ = nullptr;
    QComboBox* met_player_ = nullptr;
    QLabel* met_result_ = nullptr;

    // statistics
    QLabel* stat_today_ = nullptr;
    QLabel* stat_week_ = nullptr;
    QLabel* stat_total_ = nullptr;
    QLabel* stat_plays_ = nullptr;
    ActivityChart* chart_ = nullptr;
    QVBoxLayout* stat_artists_layout_ = nullptr;
    QVBoxLayout* stat_artists_body_ = nullptr;
    QVBoxLayout* stat_tracks_layout_ = nullptr;
    QVBoxLayout* stat_tracks_body_ = nullptr;

    // covers
    QNetworkAccessManager nam_;
    QHash<QString, QPixmap> cover_cache_;
    QString current_cover_url_;

    pipeline::PipelineMedia preview_media_;
    QTimer ui_timer_;
    int stats_tick_ = 0;
};
