// ui::theme: Nowcast's look. A broadcast-console style: warm ink and paper
// tones, one signal accent, monospace labels, small square corners.
#pragma once

#include <QApplication>
#include <QColor>
#include <QPalette>
#include <QStyleHints>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <cmath>

Q_DECLARE_LOGGING_CATEGORY(logApp)

namespace ui {
namespace theme {

enum class Theme { System, Light, Dark };

struct Palette {
    QString window;        // app background
    QString surface;       // sidebar / panels
    QString elevated;      // cards, inputs, menus
    QString hover;
    QString border;
    QString border_strong;
    QString text;
    QString text_secondary;
    QString text_muted;
    QString accent;
    QString accent_text;
    QString accent_soft;   // translucent accent for selections
    bool dark;
};

inline QString default_accent() { return QStringLiteral("#EF5B34"); }

inline double linear_channel(double c) {
    return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

inline double luminance(const QColor& c) {
    return 0.2126 * linear_channel(c.redF()) + 0.7152 * linear_channel(c.greenF())
           + 0.0722 * linear_channel(c.blueF());
}

// Pick dark ink or white text, whichever has more contrast on the accent.
inline QString accent_text_for(const QColor& accent) {
    const double l = luminance(accent);
    const double on_white = 1.05 / (l + 0.05);
    const double on_ink = (l + 0.05) / (luminance(QColor("#141311")) + 0.05);
    return on_white >= on_ink ? QStringLiteral("#FFFFFF") : QStringLiteral("#141311");
}

inline QString accent_soft_for(const QColor& accent, bool dark) {
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(accent.red()).arg(accent.green()).arg(accent.blue())
        .arg(dark ? 46 : 40);
}

inline Palette palette(Theme t, bool system_is_dark = true,
                       const QString& accent_hex = default_accent()) {
    const bool dark = (t == Theme::Dark) || (t == Theme::System && system_is_dark);
    QColor accent(accent_hex);
    if (!accent.isValid()) accent = QColor(default_accent());
    const QString accent_clean = accent.name();
    const QString accent_text = accent_text_for(accent);
    const QString accent_soft = accent_soft_for(accent, dark);
    if (dark) {
        return {u"#131211"_s, u"#181715"_s, u"#201E1B"_s, u"#272521"_s,
                u"#2D2A25"_s, u"#3D3932"_s, u"#F1EDE4"_s, u"#A9A295"_s,
                u"#756F63"_s, accent_clean, accent_text, accent_soft, true};
    }
    return {u"#F2EEE5"_s, u"#F8F5EE"_s, u"#FCFAF4"_s, u"#E9E4D8"_s,
            u"#D9D3C5"_s, u"#BEB7A6"_s, u"#1A1916"_s, u"#6B6559"_s,
            u"#958E7E"_s, accent_clean, accent_text, accent_soft, false};
}

inline bool system_is_dark() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
    // Qt < 6.5 has no colorScheme(); fall back to the window colour lightness.
    return QGuiApplication::palette().color(QPalette::Window).lightness() < 128;
#endif
}

inline QString stylesheet(const Palette& p) {
    QString qss = R"(
QWidget {
    background-color: %WINDOW%;
    color: %TEXT%;
    font-size: 10pt;
}
QDialog, QMessageBox { background-color: %WINDOW%; }
QLabel { background: transparent; }

/* ---- sidebar ---- */
QWidget#sidebarPane {
    background-color: %SURFACE%;
    border-right: 1px solid %BORDER%;
}
QLabel#sidebarBrand {
    font-size: 18pt;
    font-weight: 800;
    letter-spacing: -0.6px;
}
QLabel#sidebarTagline {
    font-family: monospace;
    font-size: 7pt;
    font-weight: 600;
    letter-spacing: 1.4px;
    color: %TEXT_MUTED%;
}
QLabel#sidebarVersion {
    font-family: monospace;
    font-size: 7.5pt;
    letter-spacing: 0.6px;
    color: %TEXT_MUTED%;
}
QListWidget#sidebar {
    background-color: transparent;
    border: none;
    outline: none;
}
QListWidget#sidebar::item {
    font-family: monospace;
    font-size: 8.5pt;
    font-weight: 600;
    letter-spacing: 0.6px;
    color: %TEXT_SECONDARY%;
    padding: 9px 10px;
    border-radius: 3px;
    margin: 1px 0;
}
QListWidget#sidebar::item:hover {
    color: %TEXT%;
    background-color: %HOVER%;
}
QListWidget#sidebar::item:selected {
    color: %ACCENT_TEXT%;
    background-color: %ACCENT%;
    font-weight: 700;
}

/* ---- page chrome ---- */
QLabel#pageEyebrow {
    font-family: monospace;
    font-size: 7.5pt;
    font-weight: 700;
    letter-spacing: 1.6px;
    color: %ACCENT%;
}
QLabel#pageTitle {
    font-size: 24pt;
    font-weight: 800;
    letter-spacing: -0.6px;
}
QLabel#pageSubtitle { color: %TEXT_SECONDARY%; font-size: 9.5pt; }
QFrame#rule {
    background-color: %BORDER%;
    border: none;
    min-height: 1px;
    max-height: 1px;
}
QLabel#sectionTitle {
    font-family: monospace;
    color: %TEXT_SECONDARY%;
    font-size: 8pt;
    font-weight: 700;
    letter-spacing: 1.2px;
}
QFrame#card, QFrame#statCard {
    background-color: %SURFACE%;
    border: 1px solid %BORDER%;
    border-radius: 6px;
}
QFrame#heroCard {
    background-color: %ELEVATED%;
    border: 1px solid %BORDER%;
    border-radius: 6px;
}
QLabel#statValue {
    font-family: monospace;
    font-size: 20pt;
    font-weight: 700;
}
QLabel#statLabel {
    font-family: monospace;
    color: %TEXT_MUTED%;
    font-size: 7.5pt;
    font-weight: 700;
    letter-spacing: 1.4px;
}
QLabel#pill, QLabel#pillOn, QLabel#pillOff {
    border-radius: 2px;
    padding: 2px 7px;
    font-family: monospace;
    font-size: 7.5pt;
    font-weight: 700;
    letter-spacing: 0.9px;
    background-color: transparent;
    border: 1px solid %BORDER_STRONG%;
    color: %TEXT_SECONDARY%;
}
QLabel#pillOn { border-color: %ACCENT%; color: %ACCENT%; }
QLabel#pillOff { color: %TEXT_MUTED%; border-color: %BORDER%; }
QLabel#muted { color: %TEXT_MUTED%; font-size: 9pt; }
QLabel#trackTitle {
    font-size: 24pt;
    font-weight: 800;
    letter-spacing: -0.6px;
}
QLabel#trackSub { color: %TEXT_SECONDARY%; font-size: 12pt; }
QLabel#trackAlbum {
    font-family: monospace;
    color: %TEXT_MUTED%;
    font-size: 8.5pt;
    letter-spacing: 0.3px;
}
QLabel#bigTime {
    font-family: monospace;
    font-size: 8.5pt;
    color: %TEXT_SECONDARY%;
}

/* ---- scroll areas ---- */
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget > QWidget { background: transparent; }
QScrollBar:vertical { background: transparent; width: 9px; margin: 2px; }
QScrollBar::handle:vertical { background: %BORDER_STRONG%; border-radius: 2px; min-height: 30px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
QScrollBar:horizontal { background: transparent; height: 9px; margin: 2px; }
QScrollBar::handle:horizontal { background: %BORDER_STRONG%; border-radius: 2px; min-width: 30px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }

/* ---- group cards ---- */
QGroupBox {
    background-color: %SURFACE%;
    border: 1px solid %BORDER%;
    border-radius: 6px;
    margin-top: 2.2ex;
    padding: 14px 10px 10px 10px;
    font-weight: 500;
}
QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 10px;
    top: 0px;
    padding: 0 6px;
    color: %TEXT_SECONDARY%;
    background-color: %WINDOW%;
    font-family: monospace;
    font-size: 8pt;
    font-weight: 700;
    letter-spacing: 1.2px;
}

/* ---- inputs ---- */
QLineEdit, QSpinBox {
    background-color: %ELEVATED%;
    border: 1px solid %BORDER%;
    border-radius: 4px;
    padding: 6px 9px;
    selection-background-color: %ACCENT%;
    selection-color: %ACCENT_TEXT%;
}
QLineEdit:hover, QSpinBox:hover { border-color: %BORDER_STRONG%; }
QLineEdit:focus, QSpinBox:focus { border-color: %ACCENT%; }
QLineEdit::placeholder { color: %TEXT_MUTED%; }
QSpinBox::up-button, QSpinBox::down-button {
    background: %HOVER%;
    border: none;
    width: 16px;
}
QSpinBox::up-button:hover, QSpinBox::down-button:hover { background: %BORDER_STRONG%; }
QSpinBox::up-arrow { image: url(:/icons/chevron-up.png); width: 8px; height: 8px; }
QSpinBox::down-arrow { image: url(:/icons/chevron-down.png); width: 8px; height: 8px; }

/* ---- combo boxes ---- */
QComboBox {
    background-color: %ELEVATED%;
    border: 1px solid %BORDER%;
    border-radius: 4px;
    padding: 6px 10px;
    padding-right: 26px;
}
QComboBox:hover { border-color: %BORDER_STRONG%; }
QComboBox:focus { border-color: %ACCENT%; }
QComboBox::drop-down { border: none; width: 22px; }
QComboBox::down-arrow { image: url(:/icons/chevron-down.png); width: 10px; height: 10px; }
QComboBox QAbstractItemView {
    background-color: %ELEVATED%;
    border: 1px solid %BORDER_STRONG%;
    border-radius: 4px;
    padding: 4px;
    selection-background-color: %ACCENT%;
    selection-color: %ACCENT_TEXT%;
    outline: none;
}

/* ---- checkboxes ---- */
QCheckBox { spacing: 9px; background: transparent; }
QCheckBox::indicator {
    width: 16px; height: 16px;
    border: 1px solid %BORDER_STRONG%;
    border-radius: 3px;
    background-color: %ELEVATED%;
}
QCheckBox::indicator:hover { border-color: %ACCENT%; }
QCheckBox::indicator:checked {
    background-color: %ACCENT%;
    border-color: %ACCENT%;
    image: url(:/icons/check.png);
}
QCheckBox::indicator:focus { border-color: %ACCENT%; }

/* ---- buttons ---- */
QPushButton {
    background-color: %ELEVATED%;
    border: 1px solid %BORDER%;
    border-radius: 4px;
    padding: 6px 14px;
    font-weight: 500;
}
QPushButton:hover { background-color: %HOVER%; border-color: %BORDER_STRONG%; }
QPushButton:pressed { background-color: %BORDER%; }
QPushButton:disabled { color: %TEXT_MUTED%; }
QPushButton:checked {
    background-color: %ACCENT%;
    color: %ACCENT_TEXT%;
    border: 1px solid %ACCENT%;
    font-weight: 700;
}
QPushButton#primary {
    background-color: %ACCENT%;
    color: %ACCENT_TEXT%;
    border: 1px solid %ACCENT%;
    font-weight: 700;
}
QPushButton#primary:hover { border-color: %TEXT%; }
QPushButton#danger { color: #D9463B; }
QPushButton#seg {
    font-family: monospace;
    font-size: 8pt;
    font-weight: 700;
    letter-spacing: 0.8px;
    padding: 5px 14px;
}
QPushButton#transport {
    font-family: monospace;
    font-size: 8.5pt;
    font-weight: 700;
    letter-spacing: 0.8px;
    padding: 0 14px;
    border-radius: 4px;
    min-width: 78px;
    min-height: 34px;
    max-height: 34px;
}
QPushButton#transportPrimary {
    font-family: monospace;
    font-size: 8.5pt;
    font-weight: 700;
    letter-spacing: 0.8px;
    padding: 0 18px;
    border-radius: 4px;
    min-width: 100px;
    min-height: 34px;
    max-height: 34px;
    background-color: %ACCENT%;
    color: %ACCENT_TEXT%;
    border: 1px solid %ACCENT%;
}
QPushButton#swatch {
    border-radius: 3px;
    min-width: 22px; max-width: 22px;
    min-height: 22px; max-height: 22px;
    padding: 0;
    border: 2px solid %BORDER%;
}
QPushButton#swatch:hover { border-color: %TEXT%; }
QPushButton#swatch[selected="true"] { border: 2px solid %TEXT%; }
QPushButton#mini {
    padding: 3px 10px;
    font-size: 9pt;
    border-radius: 4px;
}

/* ---- progress ---- */
QProgressBar#trackProgress {
    background-color: %HOVER%;
    border: none;
    border-radius: 2px;
    min-height: 5px;
    max-height: 5px;
    text-align: center;
}
QProgressBar#trackProgress::chunk {
    background-color: %ACCENT%;
    border-radius: 2px;
}

/* ---- menus (tray) ---- */
QMenu {
    background-color: %ELEVATED%;
    border: 1px solid %BORDER_STRONG%;
    border-radius: 4px;
    padding: 5px;
}
QMenu::item { padding: 7px 24px 7px 10px; border-radius: 3px; color: %TEXT%; }
QMenu::item:selected { background-color: %ACCENT%; color: %ACCENT_TEXT%; }
QMenu::item:disabled { color: %TEXT_MUTED%; }
QMenu::separator { height: 1px; background: %BORDER%; margin: 5px 4px; }
QMenu::indicator {
    width: 14px; height: 14px;
    border-radius: 2px;
    background: %ELEVATED%;
    border: 1px solid %BORDER_STRONG%;
}
QMenu::indicator:checked { background: %ACCENT%; image: url(:/icons/check.png); }

/* ---- tooltips ---- */
QToolTip {
    background-color: %ELEVATED%;
    color: %TEXT%;
    border: 1px solid %BORDER_STRONG%;
    border-radius: 3px;
    padding: 5px 8px;
}
)";
    const QMap<QString, QString> map = {
        {"%WINDOW%", p.window},       {"%SURFACE%", p.surface},
        {"%ELEVATED%", p.elevated},   {"%HOVER%", p.hover},
        {"%BORDER%", p.border},       {"%BORDER_STRONG%", p.border_strong},
        {"%TEXT%", p.text},           {"%TEXT_SECONDARY%", p.text_secondary},
        {"%TEXT_MUTED%", p.text_muted}, {"%ACCENT%", p.accent},
        {"%ACCENT_TEXT%", p.accent_text}, {"%SELECTION%", p.accent_soft},
    };
    for (auto it = map.begin(); it != map.end(); ++it)
        qss.replace(it.key(), it.value());
    return qss;
}

inline void apply(QApplication* app, Theme t, const QString& accent = default_accent()) {
    const bool dark = system_is_dark();
    const Palette p = palette(t, dark, accent);
    app->setStyleSheet(stylesheet(p));
    app->setProperty("theme_dark", p.dark);
    app->setProperty("theme_accent", p.accent);
    app->setProperty("theme_accent_text", p.accent_text);
    app->setProperty("theme_window", p.window);
    app->setProperty("theme_surface", p.surface);
    app->setProperty("theme_elevated", p.elevated);
    app->setProperty("theme_border", p.border);
    app->setProperty("theme_border_strong", p.border_strong);
    app->setProperty("theme_text", p.text);
    app->setProperty("theme_text_muted", p.text_muted);
    qCInfo(logApp) << "theme applied:" << (p.dark ? "dark" : "light")
                   << "(setting:" << (t == Theme::System ? "system" : t == Theme::Light ? "light" : "dark")
                   << "system:" << (dark ? "dark" : "light") << "accent:" << p.accent << ")";
}

inline Theme theme_from_setting(const QString& v) {
    if (v == "light") return Theme::Light;
    if (v == "dark") return Theme::Dark;
    return Theme::System;
}

} // namespace theme

// aliases used by Application/SettingsWindow wiring
using ThemeMode = theme::Theme;
inline ThemeMode theme_from_string(const QString& v) {
    return theme::theme_from_setting(v);
}
} // namespace ui
