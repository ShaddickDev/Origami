#include "foldswitch.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QtMath>

#include "style.h"

FoldSwitch::FoldSwitch(QWidget *parent) : Tactile(parent) {
    follow(&m_fold);
    m_fold.snap(0.0);
    setCursor(Qt::PointingHandCursor);
    setAccessibleName(tr("Toggle switch"));
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

qreal FoldSwitch::rest() const { return m_checked ? 1.0 : 0.0; }

void FoldSwitch::setChecked(bool checked) {
    if (checked == m_checked)
        return;
    m_checked = checked;
    m_fold.setTarget(rest());
    update();
}

void FoldSwitch::flip() {
    m_flick = 0;
    commit(!m_checked);
}

void FoldSwitch::commit(bool checked) {
    const bool was = m_checked;
    m_checked = checked;
    m_fold.fling(rest(), m_flick);
    if (was != checked) {
        if (checked)
            Burst::from(this, pillRect().center());
        emit toggled(checked);
    }
}

QRectF FoldSwitch::pillRect() const {
    const qreal w = qMin<qreal>(44.0, qMax<qreal>(28.0, width() - 6.0));
    const qreal h = qMin<qreal>(24.0, qMax<qreal>(18.0, height() - 6.0));
    return QRectF((width() - w) / 2.0, (height() - h) / 2.0, w, h);
}

void FoldSwitch::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(isEnabled() ? 1.0 : 0.42);

    const QRectF track = pillRect();
    const qreal r = track.height() / 2.0;
    const qreal t = qBound<qreal>(0.0, m_fold.value(), 1.0);
    const qreal hover = qBound<qreal>(0.0, m_hover.value(), 1.0);
    const qreal press = qBound<qreal>(0.0, m_press.value(), 1.0);

    // Track: soft neutral pill when off, smooth transition into theme accent when on.
    const QColor offBg = Style::mix(st.paperHi(), st.ink(), (st.light() ? 0.14 : 0.16) + 0.05 * hover);
    const QColor onBg = Style::mix(st.accent(), Qt::white, 0.08 * hover);
    const QColor trackBg = Style::mix(offBg, onBg, t);
    const QColor trackBorder = Style::mix(Style::alpha(st.ink(), st.light() ? 0.22 : 0.20),
                                          Style::alpha(st.accent(), 0.75), t);

    p.setPen(QPen(trackBorder, 1.0));
    p.setBrush(trackBg);
    p.drawRoundedRect(track, r, r);

    // Thumb: smooth circular pill knob with subtle tactile stretch while pressed.
    const qreal pad = 3.0;
    const qreal thumbH = track.height() - pad * 2.0;
    const qreal thumbW = thumbH + press * 3.0;
    const qreal minX = track.left() + pad;
    const qreal maxX = track.right() - pad - thumbW;
    const qreal thumbX = minX + (maxX - minX) * t;
    const QRectF thumb(thumbX, track.top() + pad, thumbW, thumbH);
    const qreal thumbR = thumbH / 2.0;

    // Subtle elevation shadow under the thumb.
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, st.light() ? 36 : 75));
    p.drawRoundedRect(thumb.translated(0, 1.0), thumbR, thumbR);

    const QColor offThumb = st.light() ? QColor(255, 255, 255) : Style::mix(st.ink(), Qt::white, 0.55);
    const QColor onThumb = st.onAccent();
    const QColor thumbFill = Style::mix(offThumb, onThumb, t);
    p.setBrush(thumbFill);
    p.setPen(QPen(Style::alpha(Qt::black, st.light() ? 0.08 : 0.16), 0.75));
    p.drawRoundedRect(thumb, thumbR, thumbR);

    if (hasFocus() && keyboardFocus())
        st.focusRing(p, track, r);
}

qreal FoldSwitch::foldAt(QPointF pos) const {
    const QRectF track = pillRect();
    const qreal span = qMax<qreal>(1.0, track.width() - track.height());
    return qBound<qreal>(0.0, (pos.x() - (track.left() + track.height() / 2.0)) / span, 1.0);
}

void FoldSwitch::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton)
        return;
    m_press.setTarget(1);
    m_pressPos = event->position();
    m_dragging = false;
    m_flick = 0;
    m_lastFold = m_fold.value();
    m_moveClock.restart();
}

void FoldSwitch::mouseMoveEvent(QMouseEvent *event) {
    if (!(event->buttons() & Qt::LeftButton))
        return;
    if (!m_dragging && (event->position() - m_pressPos).manhattanLength() > 4)
        m_dragging = true;
    if (!m_dragging)
        return;
    const qreal t = foldAt(event->position());
    const qreal dt = qMax<qint64>(1, m_moveClock.restart()) / 1000.0;
    m_flick = (t - m_lastFold) / dt;
    m_lastFold = t;
    m_fold.snap(t);
}

void FoldSwitch::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton)
        return;
    m_press.setTarget(0);
    if (!m_dragging) {
        m_flick = 0;
        commit(!m_checked);
        return;
    }
    m_dragging = false;
    const qreal t = m_fold.value();
    const bool on = qAbs(m_flick) > 2.5 ? m_flick > 0 : t > 0.5;
    commit(on);
}

void FoldSwitch::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Space || event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        m_flick = 0;
        commit(!m_checked);
        return;
    }
    Tactile::keyPressEvent(event);
}

void FoldSwitch::enterEvent(QEnterEvent *event) {
    Tactile::enterEvent(event);
    update();
}

void FoldSwitch::leaveEvent(QEvent *event) {
    Tactile::leaveEvent(event);
    update();
}
