#include "dial.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <QtMath>

#include "style.h"

static constexpr qreal kPad = 10.0;

Dial::Dial(QWidget *parent) : Tactile(parent) {
    follow(&m_shown);
    setToolTip(tr("Click or drag to adjust. Hold Shift for precision, or use the arrow keys."));
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(26);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void Dial::setRange(int min, int max) {
    m_min = min;
    m_max = qMax(min + 1, max);
    setValue(m_value);
}

void Dial::setUnit(const QString &unit) {
    if (m_unit == unit)
        return;
    m_unit = unit;
    emit displayChanged();
    update();
}

void Dial::setValue(int value) {
    const int v = qBound(m_min, value, m_max);
    const bool changed = (v != m_value);
    if (!changed && !m_shown.moving() && qFuzzyCompare(m_shown.value() + 1, v + 1))
        return;
    m_value = v;
    if (!m_dragging)
        m_raw = v;
    if (!isVisible())
        m_shown.snap(v);
    else
        m_shown.setTarget(v);
    if (changed)
        emit displayChanged();
    update();
}

qreal Dial::trackStart() const { return kPad; }
qreal Dial::trackEnd() const { return qMax(kPad + 1.0, width() - kPad); }

qreal Dial::posFor(qreal value) const {
    const qreal t = qBound<qreal>(0.0, (value - m_min) / qreal(m_max - m_min), 1.0);
    const qreal a = trackStart(), b = trackEnd();
    return layoutDirection() == Qt::RightToLeft ? b - t * (b - a) : a + t * (b - a);
}

qreal Dial::valueAt(qreal x) const {
    const qreal a = trackStart(), b = trackEnd();
    qreal t = qBound<qreal>(0.0, (x - a) / qMax<qreal>(1.0, b - a), 1.0);
    if (layoutDirection() == Qt::RightToLeft)
        t = 1.0 - t;
    return m_min + t * (m_max - m_min);
}

int Dial::snapped(qreal value) const {
    const int steps = qRound((value - m_min) / m_step);
    return qBound(m_min, m_min + steps * m_step, m_max);
}

void Dial::choose(int value, qreal velocity) {
    const int v = qBound(m_min, value, m_max);
    m_shown.fling(v, velocity);
    if (v != m_value) {
        m_value = v;
        emit displayChanged();
        emit valueChanged(v);
    }
}

void Dial::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(isEnabled() ? 1.0 : 0.42);

    const qreal y = height() / 2.0;
    const qreal a = trackStart(), b = trackEnd();
    const qreal shown = qBound<qreal>(m_min, m_shown.value(), m_max);
    const qreal x = posFor(shown);
    const qreal hover = qBound<qreal>(0.0, m_hover.value(), 1.0);
    const qreal press = qBound<qreal>(0.0, m_press.value(), 1.0);

    // Track groove.
    p.setPen(QPen(Style::alpha(st.ink(), st.light() ? 0.16 : 0.21), 5.0, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(a, y), QPointF(b, y));

    // Active filled segment.
    const qreal origin = layoutDirection() == Qt::RightToLeft ? b : a;
    p.setPen(QPen(st.accent(), 5.0, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(origin, y), QPointF(x, y));

    // Soft hover/drag halo.
    const qreal halo = qMax(hover, press);
    if (halo > 0.01) {
        p.setPen(Qt::NoPen);
        p.setBrush(Style::alpha(st.accent(), 0.20 * halo));
        p.drawEllipse(QPointF(x, y), 12.0 + 1.5 * press, 12.0 + 1.5 * press);
    }

    // Crisp elevated thumb.
    const qreal thumbR = 7.5 + 0.8 * hover - 0.4 * press;
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, st.light() ? 32 : 70));
    p.drawEllipse(QPointF(x, y + 1.0), thumbR, thumbR);

    p.setPen(QPen(st.ground(), 2.0));
    p.setBrush(st.accent());
    p.drawEllipse(QPointF(x, y), thumbR, thumbR);

    if (hasFocus() && keyboardFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(st.ink(), 1.25));
        p.drawEllipse(QPointF(x, y), thumbR + 2.5, thumbR + 2.5);
    }
}

void Dial::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton)
        return;
    m_dragging = true;
    m_press.setTarget(1);
    m_lastPos = event->position();
    if (event->modifiers().testFlag(Qt::ShiftModifier)) {
        m_raw = m_value;
    } else {
        m_raw = valueAt(event->position().x());
        m_shown.snap(m_raw);
        const int v = snapped(m_raw);
        if (v != m_value) {
            m_value = v;
            emit displayChanged();
            emit valueChanged(v);
        }
    }
}

void Dial::mouseMoveEvent(QMouseEvent *event) {
    if (!m_dragging)
        return;
    const QPointF pos = event->position();
    if (event->modifiers().testFlag(Qt::ShiftModifier)) {
        const qreal dx = pos.x() - m_lastPos.x();
        const qreal sign = layoutDirection() == Qt::RightToLeft ? -1.0 : 1.0;
        const qreal span = qMax<qreal>(1.0, (trackEnd() - trackStart()) * 5.0);
        m_raw = qBound<qreal>(m_min, m_raw + sign * dx * (m_max - m_min) / span, m_max);
    } else {
        m_raw = valueAt(pos.x());
    }
    m_lastPos = pos;
    m_shown.snap(m_raw);
    const int v = snapped(m_raw);
    if (v != m_value) {
        m_value = v;
        emit displayChanged();
        emit valueChanged(v);
    }
}

void Dial::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton || !m_dragging)
        return;
    m_dragging = false;
    m_press.setTarget(0);
    m_shown.snap(m_value);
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
