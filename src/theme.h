// ui::theme — Nowcast's look: dark/light/system themes with a configurable
// accent colour, applied as one application-wide stylesheet.
#pragma once

#include <QApplication>
#include <QColor>
#include <QStyleHints>
#include <QGuiApplication>
#include <QPalette>
#include <QLoggingCategory>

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
    QString accent_soft;   // translucent accent for selection / pills
    bool dark;
};

inline QString default_accent() { return QStringLiteral("#9EDAFE"); }

inline QString accent_text_for(const QColor& accent) {
    // dark text on bright accents, white text on dark accents
    const double lum = 0.2126 * accent.redF() + 0.7152 * accent.greenF()
                       + 0.0722 * accent.blueF();
    return lum > 0.55 ? QStringLiteral("#0B141B") : QStringLiteral("#FFFFFF");
}

inline QString accent_soft_for(const QColor& accent, bool dark) {
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(accent.red()).arg(accent.green()).arg(accent.blue())
        .arg(dark ? 42 : 38);
}

inline Palette palette(Theme t, bool system_is_dark = true,
                       const QString& accent_hex = default_accent()) {
    const bool dark = (t == Theme::Dark) || (t == Theme::System && system_is_dark);
    QColor accent(accent_hex);
    if (!accent.isValid()) accent = QColor(default_accent());
    const QString accent_hex_clean = accent.name();
    const QString accent_text = accent_text_for(accent);
    const QString accent_soft = accent_soft_for(accent, dark);
    if (dark) {
        return {u"#111113"_s, u"#17171A"_s, u"#202024"_s, u"#2B2B31"_s,
                u"#2C2C33"_s, u"#3A3A43"_s, u"#F4F4F6"_s, u"#A6A6B0"_s,
                u"#777782"_s, accent_hex_clean, accent_text, accent_soft, true};
    }
    return {u"#F4F5F8"_s, u"#FBFBFD"_s, u"#FFFFFF"_s, u"#ECEEF3"_s,
            u"#E1E3EA"_s, u"#C9CCD6"_s, u"#17181C"_s, u"#5C5F6B"_s,
            u"#8E92A0"_s, accent_hex_clean, accent_text, accent_soft, false};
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

/* ---- settings sidebar ---- */
QWidget#sidebarPane {
    background-color: %SURFACE%;
    border-right: 1px solid %BORDER%;
}
QLabel#sidebarBrand { font-size: 15pt; font-weight: 700; letter-spacing: 0.3px; }
QLabel#sidebarTagline { color: %TEXT_MUTED%; font-size: 8.5pt; }
QLabel#sidebarVersion { color: %TEXT_MUTED%; font-size: 8.5pt; }
QListWidget#sidebar {
    background-color: transparent;
    border: none;
    outline: none;
    font-size: 10.5pt;
}
QListWidget#sidebar::item {
    color: %TEXT_SECONDARY%;
    padding: 9px 12px;
    border-radius: 8px;
    margin: 2px 0;
}
QListWidget#sidebar::item:hover {
    color: %TEXT%;
    background-color: %HOVER%;
}
QListWidget#sidebar::item:selected {
    color: %TEXT%;
    background-color: %SELECTION%;
    font-weight: 600;
}

/* ---- page chrome ---- */
QLabel#pageTitle { font-size: 20pt; font-weight: 700; letter-spacing: -0.2px; }
QLabel#pageSubtitle { color: %TEXT_SECONDARY%; font-size: 10pt; }
QLabel#sectionTitle {
    color: %TEXT_SECONDARY%;
    font-size: 8.5pt;
    font-weight: 700;
    letter-spacing: 1px;
}
QFrame#card {
    background-color: %SURFACE%;
    border: 1px solid %BORDER%;
    border-radius: 12px;
}
QFrame#heroCard {
    background-color: %ELEVATED%;
    border: 1px solid %BORDER%;
    border-radius: 14px;
}
QFrame#statCard {
    background-color: %SURFACE%;
    border: 1px solid %BORDER%;
    border-radius: 12px;
}
QLabel#statValue { font-size: 18pt; font-weight: 700; }
QLabel#statLabel {
    color: %TEXT_MUTED%;
    font-size: 8.5pt;
    font-weight: 600;
    letter-spacing: 0.6px;
}
QLabel#pill {
    border-radius: 10px;
    padding: 3px 10px;
    font-size: 8.5pt;
    font-weight: 600;
    background-color: %HOVER%;
    color: %TEXT_SECONDARY%;
}
QLabel#pillOn { background-color: %SELECTION%; color: %ACCENT%; }
QLabel#pillOff { background-color: %HOVER%; color: %TEXT_MUTED%; }
QLabel#muted { color: %TEXT_MUTED%; font-size: 9pt; }
QLabel#trackTitle { font-size: 15pt; font-weight: 700; }
QLabel#trackSub { color: %TEXT_SECONDARY%; font-size: 10.5pt; }
QLabel#trackAlbum { color: %TEXT_MUTED%; font-size: 9.5pt; }
QLabel#bigTime { font-size: 9.5pt; color: %TEXT_SECONDARY%; font-variant-numeric: tabular-nums; }

/* ---- scroll areas ---- */
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget > QWidget { background: transparent; }
QScrollBar:vertical { background: transparent; width: 9px; margin: 2px; }
QScrollBar::handle:vertical { background: %BORDER%; border-radius: 3px; min-height: 30px; }
QScrollBar::handle:vertical:hover { background: %BORDER_STRONG%; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
QScrollBar:horizontal { background: transparent; height: 9px; margin: 2px; }
QScrollBar::handle:horizontal { background: %BORDER%; border-radius: 3px; min-width: 30px; }
QScrollBar::handle:horizontal:hover { background: %BORDER_STRONG%; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }

/* ---- group cards ---- */
QGroupBox {
    background-color: %SURFACE%;
    border: 1px solid %BORDER%;
    border-radius: 12px;
    margin-top: 2.2ex;
    padding: 14px 10px 10px 10px;
    font-weight: 600;
}
QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 12px;
    top: 0px;
    padding: 0 6px;
    color: %TEXT_SECONDARY%;
    background-color: %WINDOW%;
    font-size: 9pt;
    letter-spacing: 0.5px;
}

/* ---- inputs ---- */
QLineEdit, QSpinBox {
    background-color: %ELEVATED%;
    border: 1px solid %BORDER%;
    border-radius: 8px;
    padding: 6px 10px;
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
    border-radius: 8px;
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
    border-radius: 8px;
    padding: 4px;
    selection-background-color: %SELECTION%;
    selection-color: %TEXT%;
    outline: none;
}

/* ---- checkboxes ---- */
QCheckBox { spacing: 9px; background: transparent; }
QCheckBox::indicator {
    width: 18px; height: 18px;
    border: 1px solid %BORDER_STRONG%;
    border-radius: 5px;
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
    border-radius: 8px;
    padding: 7px 16px;
    font-weight: 500;
}
QPushButton:hover { background-color: %HOVER%; border-color: %BORDER_STRONG%; }
QPushButton:pressed { background-color: %BORDER%; }
QPushButton:disabled { color: %TEXT_MUTED%; }
QPushButton#primary {
    background-color: %ACCENT%;
    color: %ACCENT_TEXT%;
    border: 1px solid %ACCENT%;
    font-weight: 700;
}
QPushButton#primary:hover { background-color: %ACCENT%; border-color: %TEXT%; }
QPushButton#danger { color: #E5484D; }
QPushButton#iconButton {
    padding: 0;
    border-radius: 18px;
    min-width: 36px; max-width: 36px;
    min-height: 36px; max-height: 36px;
    font-size: 13pt;
    font-weight: 700;
}
QPushButton#transport {
    padding: 0 16px;
    border-radius: 18px;
    min-width: 78px;
    min-height: 36px;
    max-height: 36px;
}
QPushButton#transportPrimary {
    padding: 0 22px;
    border-radius: 18px;
    min-width: 104px;
    min-height: 36px;
    max-height: 36px;
    background-color: %ACCENT%;
    color: %ACCENT_TEXT%;
    border: 1px solid %ACCENT%;
    font-weight: 700;
}
QPushButton:checked {
    background-color: %ACCENT%;
    color: %ACCENT_TEXT%;
    border: 1px solid %ACCENT%;
    font-weight: 700;
}
QPushButton#swatch {
    border-radius: 12px;
    min-width: 24px; max-width: 24px;
    min-height: 24px; max-height: 24px;
    padding: 0;
    border: 2px solid %BORDER%;
}
QPushButton#swatch:hover { border-color: %TEXT%; }
QPushButton#swatch[selected="true"] { border: 2px solid %TEXT%; }
QPushButton#mini {
    padding: 3px 10px;
    font-size: 9pt;
    border-radius: 6px;
}

/* ---- progress ---- */
QProgressBar#trackProgress {
    background-color: %HOVER%;
    border: none;
    border-radius: 3px;
    min-height: 6px;
    max-height: 6px;
    text-align: center;
}
QProgressBar#trackProgress::chunk {
    background-color: %ACCENT%;
    border-radius: 3px;
}

/* ---- menus (tray) ---- */
QMenu {
    background-color: %ELEVATED%;
    border: 1px solid %BORDER_STRONG%;
    border-radius: 8px;
    padding: 6px;
}
QMenu::item { padding: 7px 24px 7px 12px; border-radius: 5px; color: %TEXT%; }
QMenu::item:selected { background-color: %SELECTION%; }
QMenu::item:disabled { color: %TEXT_MUTED%; }
QMenu::separator { height: 1px; background: %BORDER%; margin: 6px 4px; }
QMenu::indicator {
    width: 16px; height: 16px;
    border-radius: 4px;
    background: %ELEVATED%;
    border: 1px solid %BORDER_STRONG%;
}
QMenu::indicator:checked { background: %ACCENT%; image: url(:/icons/check.png); }

/* ---- tooltips ---- */
QToolTip {
    background-color: %ELEVATED%;
    color: %TEXT%;
    border: 1px solid %BORDER_STRONG%;
    border-radius: 5px;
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
