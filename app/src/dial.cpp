#include "dial.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <QtMath>

#include "style.h"

// The knob turns through 270°, from bottom left to bottom right, measured
// clockwise from twelve o'clock.
static const qreal kStart = -135, kSweep = 270;

Dial::Dial(QWidget *parent) : Tactile(parent) {
    follow(&m_shown);
    setCursor(Qt::OpenHandCursor);
}

void Dial::setRange(int min, int max) {
    m_min = min;
    m_max = qMax(min + 1, max);
    setValue(m_value);
}

void Dial::setValue(int value) {
    const int v = qBound(m_min, value, m_max);
    if (v == m_value && !m_shown.moving() && qFuzzyCompare(m_shown.value() + 1, v + 1))
        return;
    m_value = v;
    m_raw = v;
    if (m_shown.value() == 0 && !isVisible())
        m_shown.snap(v);
    else
        m_shown.setTarget(v);
    update();
}

qreal Dial::angleOf(qreal value) const { return kStart + kSweep * (value - m_min) / qreal(m_max - m_min); }

int Dial::snapped(qreal value) const {
    const int steps = qRound((value - m_min) / m_step);
    return qBound(m_min, m_min + steps * m_step, m_max);
}

void Dial::choose(int value, qreal velocity) {
    const int v = qBound(m_min, value, m_max);
    m_shown.fling(v, velocity);
    if (v != m_value) {
        m_value = v;
        emit valueChanged(v);
    }
}

qreal Dial::valueAt(QPointF pos) const {
    const QPointF c = rect().center();
    return qRadiansToDegrees(qAtan2(pos.x() - c.x(), -(pos.y() - c.y())));
}

void Dial::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal side = qMin(width(), height());
    const QPointF c = rect().center();
    const qreal R = side / 2 - 6;
    const qreal shown = m_shown.value();
    const qreal angle = angleOf(qBound<qreal>(m_min, shown, m_max));
    const auto at = [&](qreal deg, qreal r) {
        const qreal a = qDegreesToRadians(deg);
        return QPointF(c.x() + r * qSin(a), c.y() - r * qCos(a));
    };

    // Ticks: lit up to the value, and the ones near the knob's notch lean out.
    const int span = (m_max - m_min) / m_step;
    const int ticks = qMin(span, 36);
    for (int i = 0; i <= ticks; ++i) {
        const qreal v = m_min + (m_max - m_min) * qreal(i) / ticks;
        const qreal a = angleOf(v);
        const qreal near = qMax<qreal>(0, 1 - qAbs(a - angle) / 24);
        const bool lit = v <= shown + 1e-6;
        const qreal major = (i == 0 || i == ticks || i % 6 == 0) ? 1.0 : 0.0;
        QPen pen(lit ? st.accent() : st.line(), 2 + major * 0.5 + near * 1.5, Qt::SolidLine, Qt::RoundCap);
        p.setPen(pen);
        p.drawLine(at(a, R - 1 - near * 3), at(a, R - 6 - major * 3 - near * 4));
    }

    // The track and the lit arc.
    const qreal arcR = R - 15;
    const QRectF arcRect(c.x() - arcR, c.y() - arcR, arcR * 2, arcR * 2);
    const auto qtAngle = [](qreal clockFromNoon) { return int((90 - clockFromNoon) * 16); };
    p.setPen(QPen(st.line(), 5, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(arcRect, qtAngle(kStart), int(-kSweep * 16));
    if (m_hover.value() > 0.01) {
        p.setPen(QPen(Style::alpha(st.accent(), 0.18 * m_hover.value()), 12, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(arcRect, qtAngle(kStart), int(-(angle - kStart) * 16));
    }
    p.setPen(QPen(st.accent(), 5, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(arcRect, qtAngle(kStart), int(-(angle - kStart) * 16));

    // The knob: an eight-fold paper rosette that turns with the value.
    const qreal knobR = arcR - 12 - 2 * m_press.value();
    st.shadow(p, QRectF(c.x() - knobR, c.y() - knobR, knobR * 2, knobR * 2), knobR, 0.25 + 0.3 * m_hover.value());
    const int folds = 8;
    p.setPen(Qt::NoPen);
    for (int i = 0; i < folds; ++i) {
        const qreal a0 = angle + 360.0 * i / folds, a1 = angle + 360.0 * (i + 1) / folds;
        const qreal mid = (a0 + a1) / 2;
        QPainterPath face;
        face.moveTo(c);
        face.lineTo(at(a0, knobR * 0.94));
        face.lineTo(at(mid, knobR));
        face.lineTo(at(a1, knobR * 0.94));
        face.closeSubpath();
        // Light from the top left: faces turned toward it are brighter.
        const qreal light = 0.5 + 0.5 * qCos(qDegreesToRadians(mid + 45));
        p.setBrush(Style::mix(st.paper(), st.paperHi(), 0.35 + 0.65 * light * (i % 2 ? 0.75 : 1.0)));
        p.drawPath(face);
    }
    p.setPen(QPen(st.line(), 1));
    for (int i = 0; i < folds; ++i)
        p.drawLine(c, at(angle + 360.0 * i / folds, knobR * 0.94));

    // The notch.
    p.setPen(Qt::NoPen);
    p.setBrush(st.accent());
    p.drawEllipse(at(angle, knobR - 7), 3.5, 3.5);

    // The reading, on a little paper disc in the middle.
    const qreal discR = knobR * 0.52;
    p.setBrush(st.paper());
    p.setPen(QPen(st.line(), 1));
    p.drawEllipse(c, discR, discR);
    p.setPen(st.ink());
    p.setFont(st.font(discR * 0.62, QFont::DemiBold));
    const int reading = snapped(shown);
    p.drawText(QRectF(c.x() - discR, c.y() - discR * 0.62, discR * 2, discR * 0.95), Qt::AlignCenter,
               QLocale().toString(reading));
    p.setPen(st.inkFaint());
    p.setFont(st.font(qMax<qreal>(9, discR * 0.26)));
    p.drawText(QRectF(c.x() - discR, c.y() + discR * 0.22, discR * 2, discR * 0.45), Qt::AlignCenter, m_unit);

    if (hasFocus() && keyboardFocus())
        st.focusRing(p, QRectF(c.x() - R, c.y() - R, R * 2, R * 2), R);
}

void Dial::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton)
        return;
    m_dragging = true;
    m_press.setTarget(1);
    m_grabAngle = valueAt(event->position());
    m_grabValue = m_value;
    m_raw = m_lastRaw = m_value;
    m_lastPos = event->position();
    m_speed = 0;
    m_clock.restart();
    setCursor(Qt::ClosedHandCursor);
}

void Dial::mouseMoveEvent(QMouseEvent *event) {
    if (!m_dragging)
        return;
    const QPointF pos = event->position();
    const QPointF c = rect().center();
    const qreal far = QLineF(c, pos).length();
    qreal delta;
    if (far > 18) {
        // Round the dial: the angle moved, unwrapped across the bottom gap.
        const qreal a = valueAt(pos);
        qreal d = a - m_grabAngle;
        while (d > 180)
            d -= 360;
        while (d < -180)
            d += 360;
        m_grabAngle = a;
        delta = d / kSweep * (m_max - m_min);
    } else {
        // Near the middle the angle is jumpy, so up and down drive it.
        delta = -(pos.y() - m_lastPos.y()) / 2.0 * (m_max - m_min) / 100.0;
    }
    m_lastPos = pos;
    m_raw = qBound<qreal>(m_min, m_raw + delta, m_max);
    const qreal dt = qMax<qint64>(1, m_clock.restart()) / 1000.0;
    m_speed = 0.6 * m_speed + 0.4 * (m_raw - m_lastRaw) / dt;
    m_lastRaw = m_raw;
    m_shown.snap(m_raw);
    const int v = snapped(m_raw);
    if (v != m_value) {
        m_value = v;
        emit valueChanged(v);
    }
}

void Dial::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton || !m_dragging)
        return;
    m_dragging = false;
    m_press.setTarget(0);
    setCursor(Qt::OpenHandCursor);
    // A spin coasts on for a moment before it settles on a step.
    const qreal coast = qAbs(m_speed) > (m_max - m_min) * 0.6 ? m_speed * 0.22 : 0;
    choose(snapped(m_raw + coast), m_speed);
}

void Dial::wheelEvent(QWheelEvent *event) {
    const int notches = event->angleDelta().y() / 120;
    if (notches == 0) {
        event->ignore();
        return;
    }
    choose(m_value + notches * m_step);
    event->accept();
}

void Dial::keyPressEvent(QKeyEvent *event) {
    const int big = qMax(m_step, (m_max - m_min) / 10);
    switch (event->key()) {
    case Qt::Key_Right:
    case Qt::Key_Up:
        choose(m_value + m_step);
        break;
    case Qt::Key_Left:
    case Qt::Key_Down:
        choose(m_value - m_step);
        break;
    case Qt::Key_PageUp:
        choose(m_value + big);
        break;
    case Qt::Key_PageDown:
        choose(m_value - big);
        break;
    case Qt::Key_Home:
        choose(m_min);
        break;
    case Qt::Key_End:
        choose(m_max);
        break;
    default:
        Tactile::keyPressEvent(event);
        return;
    }
}
