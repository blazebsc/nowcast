// ui::theme: Nowcast's look. Calm native desktop: white canvas, light grey
// sidebar, one blue accent, soft rounded panels and clear type.
#pragma once

#include <QApplication>
#include <QColor>
#include <QFont>
#include <QFontDatabase>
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
    QString window;        // main canvas
    QString surface;       // sidebar
    QString elevated;      // soft panels, inputs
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

inline QString default_accent() { return QStringLiteral("#2F7CF6"); }

inline double linear_channel(double c) {
    return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

inline double luminance(const QColor& c) {
    return 0.2126 * linear_channel(c.redF()) + 0.7152 * linear_channel(c.greenF())
           + 0.0722 * linear_channel(c.blueF());
}

// Pick white or near-black text, whichever has more contrast on the accent.
inline QString accent_text_for(const QColor& accent) {
    const double l = luminance(accent);
    const double on_white = 1.05 / (l + 0.05);
    const double on_ink = (l + 0.05) / (luminance(QColor("#111214")) + 0.05);
    return on_white >= on_ink ? QStringLiteral("#FFFFFF") : QStringLiteral("#111214");
}

inline QString accent_soft_for(const QColor& accent, bool dark) {
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(accent.red()).arg(accent.green()).arg(accent.blue())
        .arg(dark ? 46 : 28);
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
        return {u"#1F1F21"_s, u"#171719"_s, u"#2A2A2D"_s, u"#353539"_s,
                u"#343438"_s, u"#48484D"_s, u"#F2F2F7"_s, u"#A1A1A8"_s,
                u"#7C7C85"_s, accent_clean, accent_text, accent_soft, true};
    }
    return {u"#FFFFFF"_s, u"#F2F2F5"_s, u"#F7F7F9"_s, u"#E9E9ED"_s,
            u"#E5E5EA"_s, u"#D1D1D6"_s, u"#1D1D1F"_s, u"#6E6E73"_s,
            u"#98989D"_s, accent_clean, accent_text, accent_soft, false};
}

inline QString& base_font_family() {
    static QString family = QStringLiteral("Noto Sans");
    return family;
}

// Pick a clean UI font we know exists, independent of the desktop Qt theme.
// The family is also written into the stylesheet: a QSS font-size rule alone
// makes Qt re-read the platform theme font, which can be anything.
inline void apply_base_font(QApplication* app) {
    const QStringList families = QFontDatabase::families();
    for (const char* fam : {"Inter", "SF Pro Text", "Segoe UI", "Noto Sans",
                            "Cantarell", "Ubuntu", "DejaVu Sans"}) {
        const QString name = QString::fromLatin1(fam);
        if (!families.contains(name)) continue;
        base_font_family() = name;
        QFont f(name);
        f.setPointSizeF(10.0);
        app->setFont(f);
        return;
    }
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
    font-family: "%FONT%";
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
    font-size: 15pt;
    font-weight: 700;
    letter-spacing: -0.2px;
}
QLabel#sidebarTagline {
    font-size: 8.5pt;
    color: %TEXT_MUTED%;
}
QLabel#sidebarVersion {
    font-size: 8.5pt;
    color: %TEXT_MUTED%;
}
QListWidget#sidebar {
    background-color: transparent;
    border: none;
    outline: none;
}
QListWidget#sidebar::item {
    font-size: 10.5pt;
    color: %TEXT%;
    padding: 6px 9px;
    border-radius: 6px;
    margin: 1px 0;
}
QListWidget#sidebar::item:hover {
    background-color: %HOVER%;
}
QListWidget#sidebar::item:selected {
    background-color: %SELECTION%;
    color: %TEXT%;
    font-weight: 600;
}

/* ---- page chrome ---- */
QLabel#pageTitle {
    font-size: 23pt;
    font-weight: 700;
    letter-spacing: -0.5px;
}
QLabel#pageSubtitle { color: %TEXT_SECONDARY%; font-size: 10pt; }
QFrame#rule {
    background-color: %BORDER%;
    border: none;
    min-height: 1px;
    max-height: 1px;
}
QFrame#card, QFrame#statCard {
    background-color: %ELEVATED%;
    border: none;
    border-radius: 10px;
}
QFrame#heroCard {
    background-color: %ELEVATED%;
    border: none;
    border-radius: 12px;
}
QLabel#statValue {
    font-size: 21pt;
    font-weight: 700;
    letter-spacing: -0.3px;
}
QLabel#statLabel {
    color: %TEXT_SECONDARY%;
    font-size: 9pt;
}
QLabel#pill, QLabel#pillOn, QLabel#pillOff {
    border-radius: 9px;
    padding: 2px 9px;
    font-size: 8.5pt;
    font-weight: 600;
    background-color: %HOVER%;
    border: none;
    color: %TEXT_SECONDARY%;
}
QLabel#pillOn { background-color: %SELECTION%; color: %ACCENT%; }
QLabel#pillOff { color: %TEXT_MUTED%; }
QLabel#muted { color: %TEXT_MUTED%; font-size: 9pt; }
QLabel#trackTitle {
    font-size: 22pt;
    font-weight: 700;
    letter-spacing: -0.5px;
}
QLabel#trackSub { color: %TEXT_SECONDARY%; font-size: 12pt; }
QLabel#trackAlbum { color: %TEXT_MUTED%; font-size: 9.5pt; }
QLabel#bigTime { font-size: 9pt; color: %TEXT_SECONDARY%; }

/* ---- scroll areas ---- */
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget > QWidget { background: transparent; }
QScrollBar:vertical { background: transparent; width: 8px; margin: 2px; }
QScrollBar::handle:vertical { background: %BORDER_STRONG%; border-radius: 4px; min-height: 30px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
QScrollBar:horizontal { background: transparent; height: 8px; margin: 2px; }
QScrollBar::handle:horizontal { background: %BORDER_STRONG%; border-radius: 4px; min-width: 30px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }

/* ---- groups: a plain section heading, no box ---- */
QGroupBox {
    background-color: transparent;
    border: none;
    margin-top: 1.7ex;
    padding: 4px 0 0 0;
    font-weight: 500;
}
QGroupBox::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 0px;
    top: 0px;
    padding: 0;
    color: %TEXT%;
    background-color: transparent;
    font-size: 10.5pt;
    font-weight: 700;
}

/* ---- inputs ---- */
QLineEdit, QSpinBox {
    background-color: %ELEVATED%;
    border: 1px solid %BORDER%;
    border-radius: 6px;
    padding: 6px 9px;
    selection-background-color: %ACCENT%;
    selection-color: %ACCENT_TEXT%;
}
QLineEdit:focus, QSpinBox:focus { border-color: %ACCENT%; }
QLineEdit::placeholder { color: %TEXT_MUTED%; }
QSpinBox::up-button, QSpinBox::down-button {
    background: %HOVER%;
    border: none;
    width: 16px;
}
QSpinBox::up-arrow { image: url(:/icons/chevron-up.png); width: 8px; height: 8px; }
QSpinBox::down-arrow { image: url(:/icons/chevron-down.png); width: 8px; height: 8px; }

/* ---- combo boxes ---- */
QComboBox {
    background-color: %ELEVATED%;
    border: 1px solid %BORDER%;
    border-radius: 6px;
    padding: 6px 10px;
    padding-right: 26px;
}
QComboBox:focus { border-color: %ACCENT%; }
QComboBox::drop-down { border: none; width: 22px; }
QComboBox::down-arrow { image: url(:/icons/chevron-down.png); width: 10px; height: 10px; }
QComboBox QAbstractItemView {
    background-color: %WINDOW%;
    border: 1px solid %BORDER_STRONG%;
    border-radius: 8px;
    padding: 4px;
    selection-background-color: %SELECTION%;
    selection-color: %TEXT%;
    outline: none;
}

/* ---- checkboxes ---- */
QCheckBox { spacing: 8px; background: transparent; }
QCheckBox::indicator {
    width: 17px; height: 17px;
    border: 1px solid %BORDER_STRONG%;
    border-radius: 4px;
    background-color: %WINDOW%;
}
QCheckBox::indicator:checked {
    background-color: %ACCENT%;
    border-color: %ACCENT%;
    image: url(:/icons/check.png);
}
QCheckBox::indicator:focus { border-color: %ACCENT%; }

/* ---- buttons ---- */
QPushButton {
    background-color: %HOVER%;
    border: none;
    border-radius: 7px;
    padding: 6px 14px;
    font-weight: 500;
}
QPushButton:hover { background-color: %BORDER%; }
QPushButton:pressed { background-color: %BORDER_STRONG%; }
QPushButton:disabled { color: %TEXT_MUTED%; }
QPushButton:checked {
    background-color: %ACCENT%;
    color: %ACCENT_TEXT%;
    font-weight: 600;
}
QPushButton#primary {
    background-color: %ACCENT%;
    color: %ACCENT_TEXT%;
    font-weight: 600;
}
QPushButton#danger { color: #E5484D; }
QPushButton#seg { font-weight: 600; padding: 5px 14px; }
QPushButton#transport {
    padding: 0 14px;
    border-radius: 8px;
    min-width: 80px;
    min-height: 34px;
    max-height: 34px;
    font-weight: 600;
}
QPushButton#transportPrimary {
    padding: 0 18px;
    border-radius: 8px;
    min-width: 96px;
    min-height: 34px;
    max-height: 34px;
    background-color: %ACCENT%;
    color: %ACCENT_TEXT%;
    font-weight: 600;
}
QPushButton#swatch {
    border-radius: 12px;
    min-width: 24px; max-width: 24px;
    min-height: 24px; max-height: 24px;
    padding: 0;
    background-color: %HOVER%;
    border: 2px solid transparent;
}
QPushButton#swatch[selected="true"] { border: 2px solid %TEXT%; }
QPushButton#mini { padding: 3px 10px; font-size: 9pt; }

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
    background-color: %WINDOW%;
    border: 1px solid %BORDER%;
    border-radius: 9px;
    padding: 5px;
}
QMenu::item { padding: 6px 24px 6px 10px; border-radius: 5px; color: %TEXT%; }
QMenu::item:selected { background-color: %SELECTION%; color: %TEXT%; }
QMenu::item:disabled { color: %TEXT_MUTED%; }
QMenu::separator { height: 1px; background: %BORDER%; margin: 5px 4px; }
QMenu::indicator {
    width: 14px; height: 14px;
    border-radius: 3px;
    background: %WINDOW%;
    border: 1px solid %BORDER_STRONG%;
}
QMenu::indicator:checked { background: %ACCENT%; image: url(:/icons/check.png); }

/* ---- tooltips ---- */
QToolTip {
    background-color: %WINDOW%;
    color: %TEXT%;
    border: 1px solid %BORDER%;
    border-radius: 6px;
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
        {"%FONT%", base_font_family()},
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
