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

// Flat switch: rounded-square track, square knob. Checked = on. Reads the
// theme colours from application properties set by ui::theme::apply().
class ToggleSwitch : public QAbstractButton {
    Q_OBJECT
    Q_PROPERTY(qreal knob READ knob WRITE setKnob)
public:
    explicit ToggleSwitch(QWidget* parent = nullptr) : QAbstractButton(parent) {
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setFixedSize(40, 22);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        connect(this, &QAbstractButton::toggled, this, [this](bool on) {
            auto* anim = new QPropertyAnimation(this, "knob", this);
            anim->setDuration(130);
            anim->setStartValue(knob_);
            anim->setEndValue(on ? 1.0 : 0.0);
            anim->setEasingCurve(QEasingCurve::OutCubic);
            anim->start(QAbstractAnimation::DeleteWhenStopped);
        });
    }

    qreal knob() const { return knob_; }
    void setKnob(qreal v) { knob_ = v; update(); }

    QSize sizeHint() const override { return {40, 22}; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor accent(qApp->property("theme_accent").toString());
        const QColor accent_text(qApp->property("theme_accent_text").toString());
        const QColor border(qApp->property("theme_border_strong").toString());
        const QColor muted(qApp->property("theme_text_muted").toString());
        const QColor elevated(qApp->property("theme_elevated").toString());
        const QColor track = mix(elevated, accent, knob_);
        QColor edge = mix(border, accent, knob_);
        if (!isEnabled()) edge.setAlpha(110);
        p.setPen(QPen(edge, 1));
        p.setBrush(track);
        p.drawRoundedRect(QRectF(0.5, 0.5, width() - 1, height() - 1), 3, 3);
        const QColor knob_color = mix(muted, accent_text, knob_);
        const qreal d = height() - 8;
        const qreal x = 4 + knob_ * (width() - 8 - d);
        p.setPen(Qt::NoPen);
        p.setBrush(knob_color);
        p.drawRoundedRect(QRectF(x, 4, d, d), 2, 2);
        if (hasFocus()) {
            p.setPen(QPen(accent, 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 4, 4);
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

// Styled labels / cards ------------------------------------------------------

inline QLabel* label(const QString& text, const char* role = nullptr, QWidget* parent = nullptr) {
    auto* l = new QLabel(text, parent);
    if (role) l->setObjectName(QString::fromLatin1(role));
    return l;
}

inline QWidget* page_header(const QString& title, const QString& subtitle, QWidget* parent) {
    auto* box = new QWidget(parent);
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(3);
    auto* eyebrow = new QLabel(QStringLiteral("NOWCAST / %1").arg(title.toUpper()), box);
    eyebrow->setObjectName("pageEyebrow");
    v->addWidget(eyebrow);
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
    auto* rule = new QFrame(box);
    rule->setObjectName("rule");
    rule->setFixedHeight(1);
    v->addWidget(rule);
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
    v->setSpacing(2);
    value_out = new QLabel(QStringLiteral("0"), f);
    value_out->setObjectName("statValue");
    v->addWidget(value_out);
    auto* l = new QLabel(label_text.toUpper(), f);
    l->setObjectName("statLabel");
    v->addWidget(l);
    return f;
}

// Scale-and-crop a pixmap to a square with a small corner radius (or a circle).
inline QPixmap rounded_pixmap(const QPixmap& src, int size, int radius = 4, bool circle = false) {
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

// Placeholder square: accent-tinted tile with the app mark centred.
inline QPixmap placeholder_cover(int size, const QColor& tint) {
    QPixmap out(size, size);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    QColor bg = tint;
    bg.setAlpha(26);
    p.setPen(QPen(QColor(tint.red(), tint.green(), tint.blue(), 80), 1));
    p.setBrush(bg);
    p.drawRoundedRect(QRectF(0.5, 0.5, size - 1, size - 1), 4, 4);
    const QIcon icon(":/icons/app-icon.png");
    const int glyph = int(size * 0.46);
    icon.paint(&p, QRect((size - glyph) / 2, (size - glyph) / 2, glyph, glyph));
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
