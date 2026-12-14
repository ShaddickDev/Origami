#include "prismmark.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <cmath>
#include <iterator>

#include "style.h"

PrismMark::PrismMark(QWidget *parent) : Tactile(parent) {
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("Prism"));
    m_frames.setTimerType(Qt::PreciseTimer);
    m_frames.setInterval(16);
    connect(&m_frames, &QTimer::timeout, this, &PrismMark::tick);
    // Motion switched on or off takes effect at once.
    connect(&Style::get(), &Style::changed, this, &PrismMark::restart);
}

void PrismMark::restart() {
    const Motion motion = Style::get().motion();
    const bool turning = isVisible() && (motion == Motion::Full || m_boost > 0.001 || m_phase.flash > 0.001);
    if (turning && !m_frames.isActive()) {
        m_clock.restart();
        m_frames.start();
    } else if (!turning) {
        m_frames.stop();
    }
    update();
}

void PrismMark::showEvent(QShowEvent *event) {
    Tactile::showEvent(event);
    restart();
}

void PrismMark::hideEvent(QHideEvent *event) {
    Tactile::hideEvent(event);
    m_frames.stop();
}

void PrismMark::flap() {
    if (Style::get().motion() == Motion::Off)
        return;
    m_boost = qMin(4.8, m_boost + 3.0);
    m_phase.flash = qMin(1.0, m_phase.flash + 0.85);
    restart();
}

void PrismMark::enterEvent(QEnterEvent *event) {
    Tactile::enterEvent(event);
    flap();
}

void PrismMark::mousePressEvent(QMouseEvent *) {
    flap();
    Burst::from(this, rect().center());
}

void PrismMark::tick() {
    const qreal dt = qMin<qreal>(m_clock.restart() / 1000.0, 0.05);
    const bool full = Style::get().motion() == Motion::Full;
    // About one facet every two seconds, faster while flapping.
    const qreal base = full ? 0.54 : 0;
    m_rot = std::fmod(m_rot + (base + m_boost) * dt, 2 * M_PI);
    m_phase.rot = m_rot;
    m_phase.color = std::fmod(m_phase.color + ((full ? 0.13 : 0) + m_boost * 0.06) * dt, 1.0);
    m_phase.sheen = std::fmod(m_phase.sheen + ((full ? 0.26 : 0) + m_boost * 0.12) * dt, 1.0);
    m_boost = m_boost > 0.001 ? m_boost * std::exp(-dt * 3.6) : 0;
    m_phase.flash = m_phase.flash > 0.001 ? m_phase.flash * std::exp(-dt * 4.2) : 0;
    if (!full && m_boost == 0 && m_phase.flash == 0)
        m_frames.stop();
    update();
}

void PrismMark::paintEvent(QPaintEvent *) {
    QPainter p(this);
    const Style &st = Style::get();
    const qreal side = qMin(width(), height()) * (1 - 0.06 * m_press.value());
    PrismMark::paint(p, QRectF((width() - side) / 2, (height() - side) / 2, side, side), m_phase, st.light(), st.ink());
}

namespace {
// The opal: [hue°, saturation, lightness] stops, the last equal to the first
// so the colour drift wraps without a seam.
const qreal kOpal[][3] = {{174, 0.86, 0.72}, {198, 0.90, 0.70}, {228, 0.86, 0.68}, {268, 0.84, 0.70},
                          {318, 0.86, 0.72}, {350, 0.84, 0.76}, {38, 0.86, 0.74},  {174, 0.86, 0.72}};

QColor opal(qreal t, qreal satScale, qreal lightShift, qreal alpha, bool lightTheme) {
    t = std::fmod(std::fmod(t, 1.0) + 1.0, 1.0);
    const int last = int(std::size(kOpal)) - 1;
    const qreal pos = t * last;
    const int i = qMin(int(pos), last - 1);
    const qreal f = pos - i;
    const qreal *a = kOpal[i], *b = kOpal[i + 1];
    qreal dh = b[0] - a[0];
    if (dh > 180)
        dh -= 360;
    if (dh < -180)
        dh += 360;
    const qreal h = std::fmod(std::fmod(a[0] + dh * f, 360.0) + 360.0, 360.0);
    const qreal sat = qBound(0.25, (a[1] + (b[1] - a[1]) * f) * satScale, 0.98);
    const qreal l = qBound(0.26, a[2] + (b[2] - a[2]) * f + lightShift - (lightTheme ? 0.08 : 0), 0.94);
    return QColor::fromHslF(float(h / 360.0), float(sat), float(l), float(alpha));
}
} // namespace

void PrismMark::paint(QPainter &p, const QRectF &box, const Phase &ph, bool lightTheme, const QColor &outline) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const qreal s = qMin(box.width(), box.height()) / 32.0;
    const qreal step = M_PI / 3; // six sides
    const qreal rot = std::fmod(std::fmod(ph.rot, step) + step, step);
    const qreal flash = ph.flash;
    const qreal lift = 1 + flash * 0.055;
    const qreal floatY = std::sin(ph.rot * 2) * 0.35;
    p.translate(box.center().x(), box.center().y() + floatY * s);
    p.scale(s * lift, s * lift);
    p.translate(-16, -16);

    const qreal cx = 16, crownY = 4.2, midCrownY = 8.4, girdleY = 12.6, midPavY = 19.8, culetY = 28.8;
    const qreal crownW = 8.6, midCrownW = 11.4, girdleW = 13.8, midPavW = 7.6;
    const qreal tShift = ph.color;

    // A soft pearly glow.
    QRadialGradient glow(QPointF(cx, 15.5), 14.8, QPointF(cx, 15.5), 2.0);
    glow.setColorAt(0, opal(0.14 + tShift, 1.0, 0.05, 0.24 + flash * 0.16, lightTheme));
    glow.setColorAt(0.55, opal(0.56 + tShift, 0.95, -0.04, 0.10, lightTheme));
    glow.setColorAt(1, Qt::transparent);
    p.fillRect(QRectF(0, 0, 32, 32), glow);

    QPainterPath outlinePath;
    outlinePath.moveTo(cx - crownW, crownY);
    outlinePath.lineTo(cx + crownW, crownY);
    outlinePath.lineTo(cx + girdleW, girdleY);
    outlinePath.lineTo(cx, culetY);
    outlinePath.lineTo(cx - girdleW, girdleY);
    outlinePath.closeSubpath();

    p.save();
    p.setClipPath(outlinePath);
    p.setPen(Qt::NoPen);
    const auto tri = [&](QPointF a, QPointF b, QPointF c, qreal tA, qreal tB, qreal lit, qreal depth) {
        QLinearGradient g(a, c);
        const qreal top = (lit - 0.45) * 0.26 - depth * 0.16 + 0.06 + flash * 0.05;
        const qreal bottom = (lit - 0.45) * 0.22 - depth * 0.22 - 0.04;
        g.setColorAt(0, opal(tA, 0.96, top, 0.97, lightTheme));
        g.setColorAt(1, opal(tB, 1.0, bottom, 0.97, lightTheme));
        p.setBrush(g);
        p.drawPolygon(QPolygonF({a, b, c}));
    };

    QList<QLineF> creases;
    QList<qreal> ridges;
    const qreal half = M_PI / 2;
    for (int k = -2; k <= 2; ++k) {
        const qreal raw0 = -half + rot + k * step, raw1 = raw0 + step;
        if (raw1 <= -half + 0.001 || raw0 >= half - 0.001)
            continue;
        const qreal a0 = qMax(-half, raw0), a1 = qMin(half, raw1);
        const qreal mid = qBound(-half, (raw0 + raw1) / 2, half);
        const qreal u0 = std::sin(a0), u1 = std::sin(a1), um = std::sin(mid);
        if (raw0 > -half && raw0 < half)
            ridges << raw0;
        const QPointF t0(cx + u0 * crownW, crownY), t1(cx + u1 * crownW, crownY);
        const QPointF g0(cx + u0 * girdleW, girdleY), g1(cx + u1 * girdleW, girdleY);
        const QPointF cm(cx + um * midCrownW, midCrownY), pm(cx + um * midPavW, midPavY), culet(cx, culetY);
        const qreal lit = qMax(0.0, std::cos(mid + 0.36));
        const qreal litL = qMax(0.0, std::cos(mid + 0.62));
        const qreal litR = qMax(0.0, std::cos(mid + 0.08));
        const qreal t = (um + 1) * 0.32 + tShift;
        // The star crown, four folds.
        tri(t0, t1, cm, t - 0.06, t + 0.08, qMin(1.0, lit + 0.30), 0.0);
        tri(t0, cm, g0, t + 0.08, t + 0.24, qMin(1.0, litL + 0.14), 0.10);
        tri(t1, g1, cm, t + 0.20, t + 0.36, qMax(0.14, litR), 0.16);
        tri(g0, cm, g1, t + 0.30, t + 0.46, qMin(1.0, lit + 0.08), 0.12);
        // The kite pavilion, three.
        tri(g0, g1, pm, t + 0.12, t + 0.30, qMin(1.0, lit + 0.12), 0.16);
        tri(g0, pm, culet, t + 0.34, t + 0.52, qMax(0.08, litL * 0.72), 0.44);
        tri(pm, g1, culet, t - 0.10, t + 0.14, qMax(0.12, litR * 0.84), 0.30);
        if (std::cos(mid) > 0.08)
            creases << QLineF(t0, cm) << QLineF(t1, cm) << QLineF(g0, cm) << QLineF(g1, cm) << QLineF(g0, pm)
                    << QLineF(g1, pm) << QLineF(pm, culet);
    }

    // A glossy reflection sweeping across, and a thinner one behind it.
    const qreal x1 = -12 + ph.sheen * 56;
    QLinearGradient sweep(QPointF(x1 - 8.5, 2), QPointF(x1 + 8.5, 24));
    sweep.setColorAt(0, Qt::transparent);
    sweep.setColorAt(0.30, opal(0.12 + tShift, 1.0, 0.16, 0.24 + flash * 0.18, lightTheme));
    sweep.setColorAt(0.50, QColor::fromRgbF(1, 1, 1, float(qMin(1.0, 0.64 + flash * 0.24))));
    sweep.setColorAt(0.70, opal(0.64 + tShift, 1.0, 0.16, 0.22 + flash * 0.16, lightTheme));
    sweep.setColorAt(1, Qt::transparent);
    p.fillRect(QRectF(0, 0, 32, 32), sweep);
    const qreal x2 = -10 + std::fmod(ph.sheen + 0.48, 1.0) * 52;
    QLinearGradient streak(QPointF(x2 - 3.6, 3), QPointF(x2 + 3.6, 22));
    streak.setColorAt(0, Qt::transparent);
    streak.setColorAt(0.5, QColor::fromRgbF(1, 1, 1, float(0.34 + flash * 0.18)));
    streak.setColorAt(1, Qt::transparent);
    p.fillRect(QRectF(0, 0, 32, 32), streak);

    // The folds.
    QPainterPath folds;
    folds.moveTo(cx - girdleW, girdleY);
    folds.lineTo(cx + girdleW, girdleY);
    for (qreal a : ridges) {
        const qreal u = std::sin(a);
        folds.moveTo(cx + u * crownW, crownY);
        folds.lineTo(cx + u * girdleW, girdleY);
        folds.lineTo(cx, culetY);
    }
    for (const QLineF &l : creases) {
        folds.moveTo(l.p1());
        folds.lineTo(l.p2());
    }
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor::fromRgbF(1, 1, 1, lightTheme ? 0.58 : 0.52), 0.68, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(folds);
    p.restore();

    // The outline.
    QColor edge = outline;
    edge.setAlphaF(lightTheme ? 0.72 : 0.86);
    p.setPen(QPen(edge, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(outlinePath);

    // Sparkles bloom on each ridge as it passes the light.
    p.setPen(Qt::NoPen);
    for (qreal a : ridges) {
        const qreal spark = std::pow(qMax(0.0, std::cos(a + 0.42)), 10.0);
        if (spark <= 0.04)
            continue;
        const QPointF c(cx + std::sin(a) * girdleW, girdleY);
        const qreal arm = (1.6 + 2.4 * spark) * (1 + flash * 0.35), waist = arm * 0.23;
        p.setBrush(QColor::fromRgbF(1, 1, 1, float(qMin(1.0, spark * (0.95 + flash * 0.25)))));
        p.drawPolygon(QPolygonF({c + QPointF(0, -arm), c + QPointF(waist, -waist), c + QPointF(arm, 0), c + QPointF(waist, waist),
                                 c + QPointF(0, arm), c + QPointF(-waist, waist), c + QPointF(-arm, 0),
                                 c + QPointF(-waist, -waist)}));
    }
    p.restore();
}

PaperButton::PaperButton(const QString &text, bool accent, QWidget *parent)
    : Tactile(parent), m_text(text), m_accent(accent) {
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void PaperButton::setText(const QString &text) {
    m_text = text;
    updateGeometry();
    update();
}

void PaperButton::setAccent(bool accent) {
    if (m_accent == accent)
        return;
    m_accent = accent;
    update();
}

QSize PaperButton::sizeHint() const {
    const QFontMetrics fm(Style::get().font(13, QFont::DemiBold));
    return {fm.horizontalAdvance(m_text) + 32, 34};
}

void PaperButton::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal squash = 1 - 0.05 * m_press.value();
    QRectF r = QRectF(rect()).adjusted(3, 3, -3, -3);
    p.translate(r.center());
    p.scale(squash, squash);
    p.translate(-r.center());
    const qreal rad = st.smallRadius();
    st.shadow(p, r, rad, 0.1 + 0.35 * m_hover.value());
    p.setPen(m_accent ? Qt::NoPen : QPen(st.line(), 1));
    p.setBrush(m_accent ? Style::mix(st.accent(), Qt::white, 0.12 * m_hover.value())
                        : Style::mix(st.paperHi(), st.ink(), 0.05 * m_hover.value()));
    p.drawRoundedRect(r, rad, rad);
    p.setPen(m_accent ? st.onAccent() : st.ink());
    p.setFont(st.font(13, QFont::DemiBold));
    p.drawText(r, Qt::AlignCenter, m_text);
    if (hasFocus() && keyboardFocus())
        st.focusRing(p, r, rad);
}

void PaperButton::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton)
        m_press.setTarget(1);
}

void PaperButton::mouseReleaseEvent(QMouseEvent *event) {
    m_press.setTarget(0);
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
        emit clicked();
}

void PaperButton::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Space || event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
        emit clicked();
    else
        Tactile::keyPressEvent(event);
}
