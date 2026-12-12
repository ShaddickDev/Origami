#include "foldswitch.h"

#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QtMath>

#include "style.h"

// Off is a dog-ear that invites a pull; hovering lifts it a little more.
static const qreal kRest = 0.14, kPeek = 0.24;

FoldSwitch::FoldSwitch(QWidget *parent) : Tactile(parent) {
    follow(&m_fold);
    m_fold.snap(kRest);
    setCursor(Qt::PointingHandCursor);
    setAccessibleName(tr("Fold switch"));
}

qreal FoldSwitch::rest() const {
    if (m_checked)
        return 1.0;
    return m_hover.target() > 0.5 ? kPeek : kRest;
}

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
            Burst::from(this, square().center());
        emit toggled(checked);
    }
}

QRectF FoldSwitch::square() const {
    const qreal side = qMin(width(), height()) - 14;
    return QRectF((width() - side) / 2, (height() - side) / 2, side, side);
}

void FoldSwitch::geometry(qreal s, qreal t, QPolygonF *front, QPolygonF *flap) {
    // The top-right corner C folds along a line across the diagonal. With
    // a = t·s, the line meets the top edge at A = (s−a, 0) and the right edge
    // at B = (s, a), and C reflects to C' = (s−a, a). At t = 1 the line is the
    // diagonal and the paper is folded in half.
    const qreal a = qBound<qreal>(0, t, 1) * s;
    *front = QPolygonF({{0, 0}, {s - a, 0}, {s, a}, {s, s}, {0, s}});
    *flap = QPolygonF({{s - a, 0}, {s, a}, {s - a, a}});
}

void FoldSwitch::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    // Faded while it can't be folded (waiting on origamid).
    p.setOpacity(isEnabled() ? 1 : 0.4);
    const QRectF sq = square();
    const qreal s = sq.width();
    const qreal t = m_fold.value();
    const qreal squash = 1 - 0.06 * m_press.value();

    p.translate(sq.center());
    p.scale(squash, squash);
    p.translate(-s / 2, -s / 2);

    QPolygonF front, flap;
    geometry(s, t, &front, &flap);

    // The paper's shadow, then the paper.
    st.shadow(p, QRectF(0, 0, s, s), st.smallRadius(), 0.2 + 0.4 * m_hover.value());
    p.setPen(Qt::NoPen);
    QLinearGradient paper(0, 0, s, s);
    paper.setColorAt(0, Style::mix(st.paperHi(), st.ink(), st.light() ? 0.02 : 0.12));
    paper.setColorAt(1, Style::mix(st.paperHi(), st.ink(), st.light() ? 0.0 : 0.05));
    p.setBrush(paper);
    p.drawPolygon(front);
    p.setPen(QPen(st.line(), 1));
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(front);

    const qreal a = t * s;
    if (a > 0.5) {
        // The shade the flap casts on the paper, along the crease.
        const QPointF mid((s - a + s) / 2, a / 2);
        const QPointF inward = QPointF(-1, 1) / M_SQRT2;
        QLinearGradient shade(mid, mid + inward * (a * 0.5 + 6));
        shade.setColorAt(0, QColor(0, 0, 0, st.light() ? 40 : 90));
        shade.setColorAt(1, QColor(0, 0, 0, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(shade);
        p.drawPolygon(front);

        // The back of the paper: the accent, lit along the crease.
        QLinearGradient back(mid, flap[2]);
        back.setColorAt(0, Style::mix(st.accent(), Qt::white, 0.28));
        back.setColorAt(1, st.accent());
        p.setBrush(back);
        p.drawPolygon(flap);
        p.setPen(QPen(Style::alpha(Qt::white, 0.5), 1));
        p.drawLine(flap[0], flap[1]);

        // A tick drawn on the back once it's mostly over.
        const qreal tick = qBound<qreal>(0, (t - 0.7) / 0.3, 1);
        if (tick > 0) {
            QPen pen(Style::alpha(st.onAccent(), tick), qMax<qreal>(2, s * 0.06), Qt::SolidLine, Qt::RoundCap,
                     Qt::RoundJoin);
            p.setPen(pen);
            const QPointF c(s * 0.27, s * 0.73);
            const qreal k = s * 0.11;
            p.drawPolyline(QPolygonF({c + QPointF(-k, -k * 0.1), c + QPointF(-k * 0.25, k * 0.65),
                                      c + QPointF(k * 1.1, -k * 0.9)}));
        }
    }
    if (hasFocus() && keyboardFocus()) {
        p.resetTransform();
        st.focusRing(p, sq, st.smallRadius());
    }
}

qreal FoldSwitch::foldAt(QPointF pos) const {
    // The corner follows the pointer: how far it has travelled from the
    // top-right corner toward the bottom-left one.
    const QRectF sq = square();
    const QPointF local = pos - sq.topLeft();
    const qreal s = sq.width();
    return qBound<qreal>(0, ((s - local.x()) + local.y()) / (2 * s), 1);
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
    // A flick decides; otherwise wherever it was let go.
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
    if (!m_dragging)
        m_fold.setTarget(rest());
}

void FoldSwitch::leaveEvent(QEvent *event) {
    Tactile::leaveEvent(event);
    if (!m_dragging)
        m_fold.setTarget(rest());
}
