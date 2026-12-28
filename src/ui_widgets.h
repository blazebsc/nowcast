// Small reusable Nowcast widgets and painting helpers.
#pragma once

#include <QAbstractButton>
#include <QApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPropertyAnimation>
#include <QVBoxLayout>

namespace ui {

// Soft pill switch with a white round knob. Checked = on. Reads the theme
// colours from application properties set by ui::theme::apply().
class ToggleSwitch : public QAbstractButton {
    Q_OBJECT
    Q_PROPERTY(qreal knob READ knob WRITE setKnob)
public:
    explicit ToggleSwitch(QWidget* parent = nullptr) : QAbstractButton(parent) {
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFixedSize(42, 24);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        connect(this, &QAbstractButton::toggled, this, [this](bool on) {
            auto* anim = new QPropertyAnimation(this, "knob", this);
            anim->setDuration(140);
            anim->setStartValue(knob_);
            anim->setEndValue(on ? 1.0 : 0.0);
            anim->setEasingCurve(QEasingCurve::OutCubic);
            anim->start(QAbstractAnimation::DeleteWhenStopped);
        });
    }

    qreal knob() const { return knob_; }
    void setKnob(qreal v) { knob_ = v; update(); }

    QSize sizeHint() const override { return {42, 24}; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor accent(qApp->property("theme_accent").toString());
        const QColor dark = qApp->property("theme_dark").toBool() ? QColor("#3A3A3E") : QColor("#D1D1D6");
        if (!isEnabled()) { p.setOpacity(0.5); }
        const qreal r = height() / 2.0;
        p.setPen(Qt::NoPen);
        p.setBrush(mix(dark, accent, knob_));
        p.drawRoundedRect(QRectF(0, 1, width(), height() - 2), r, r);
        const qreal d = height() - 6;
        const qreal x = 3 + knob_ * (width() - 6 - d);
        p.setBrush(QColor("#FFFFFF"));
        p.drawEllipse(QRectF(x, 3, d, d));
        if (hasFocus()) {
            p.setPen(QPen(accent, 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), r, r);
        }
    }
    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Space || e->key() == Qt::Key_Return) { toggle(); return; }
        QAbstractButton::keyPressEvent(e);
    }

private:
    static QColor mix(const QColor& a, const QColor& b, qreal t) {
        t = qBound<qreal>(0.0, t, 1.0);
        return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t,
                                a.greenF() + (b.greenF() - a.greenF()) * t,
                                a.blueF() + (b.blueF() - a.blueF()) * t);
    }
    qreal knob_ = 0.0;
};

// Styled labels / helpers ----------------------------------------------------

inline QWidget* page_header(const QString& title, const QString& subtitle, QWidget* parent) {
    auto* box = new QWidget(parent);
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(2);
    auto* t = new QLabel(title, box);
    t->setObjectName("pageTitle");
    v->addWidget(t);
    if (!subtitle.isEmpty()) {
        auto* s = new QLabel(subtitle, box);
        s->setObjectName("pageSubtitle");
        s->setWordWrap(true);
        v->addWidget(s);
    }
    v->addSpacing(8);
    return box;
}

inline QFrame* card(QWidget* parent = nullptr) {
    auto* f = new QFrame(parent);
    f->setFrameShape(QFrame::NoFrame);
    f->setObjectName("card");
    return f;
}

inline QFrame* stat_card(const QString& label_text, QLabel*& value_out, QWidget* parent) {
    auto* f = new QFrame(parent);
    f->setObjectName("statCard");
    auto* v = new QVBoxLayout(f);
    v->setContentsMargins(16, 14, 16, 14);
    v->setSpacing(1);
    value_out = new QLabel(QStringLiteral("0"), f);
    value_out->setObjectName("statValue");
    v->addWidget(value_out);
    auto* l = new QLabel(label_text, f);
    l->setObjectName("statLabel");
    v->addWidget(l);
    return f;
}

// Scale-and-crop a pixmap to a square with rounded corners (or a circle).
inline QPixmap rounded_pixmap(const QPixmap& src, int size, int radius = 8, bool circle = false) {
    QPixmap out(size, size);
    out.fill(Qt::transparent);
    if (src.isNull()) return out;
    const QPixmap big = src.scaled(size, size, Qt::KeepAspectRatioByExpanding,
                                   Qt::SmoothTransformation);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath path;
    if (circle) path.addEllipse(QRectF(0, 0, size, size));
    else path.addRoundedRect(QRectF(0, 0, size, size), radius, radius);
    p.setClipPath(path);
    p.drawPixmap((size - big.width()) / 2, (size - big.height()) / 2, big);
    return out;
}

// Placeholder square: soft panel with the app mark centred.
inline QPixmap placeholder_cover(int size, const QColor& tint) {
    QPixmap out(size, size);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    QColor bg = tint;
    bg.setAlpha(24);
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(QRectF(0, 0, size, size), size * 0.1, size * 0.1);
    const QIcon icon(":/icons/app-icon.png");
    const int glyph = int(size * 0.5);
    icon.paint(&p, QRect((size - glyph) / 2, (size - glyph) / 2, glyph, glyph),
               Qt::AlignCenter, QIcon::Normal, QIcon::On);
    return out;
}

// Formats milliseconds as "3h 12m" / "12m" / "45s" / "0m".
inline QString format_duration(qint64 ms) {
    if (ms <= 0) return QStringLiteral("0m");
    const qint64 secs = ms / 1000;
    const qint64 hours = secs / 3600;
    const qint64 mins = (secs % 3600) / 60;
    if (hours > 0) return QStringLiteral("%1h %2m").arg(hours).arg(mins);
    if (mins > 0) return QStringLiteral("%1m").arg(mins);
    return QStringLiteral("%1s").arg(secs);
}

} // namespace ui
