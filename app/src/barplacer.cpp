#include "barplacer.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

#include "style.h"

BarPlacer::BarPlacer(QWidget *parent) : Tactile(parent) {
    for (Spring *s : {&m_x, &m_y, &m_w, &m_h}) {
        s->setParams(340, 24);
        follow(s);
    }
    setMouseTracking(true);
    // A picture of a real screen: its left is the screen's left in any language.
    setLayoutDirection(Qt::LeftToRight);
    setMinimumSize(220, 150);
}

QRectF BarPlacer::screenRect() const {
    // A 16:10 screen, as large as fits.
    const QRectF area = QRectF(rect()).adjusted(12, 12, -12, -12);
    qreal w = area.width(), h = w * 10 / 16;
    if (h > area.height()) {
        h = area.height();
        w = h * 16 / 10;
    }
    return QRectF(area.center().x() - w / 2, area.center().y() - h / 2, w, h);
}

QRectF BarPlacer::barRect(const QString &edge) const {
    const QRectF s = screenRect();
    const qreal thick = qMax<qreal>(8, s.height() * 0.075);
    const bool island = m_style == "island", floating = m_style == "floating";
    const qreal inset = (island || floating) ? thick * 0.45 : 0;
    const bool vertical = edge == "left" || edge == "right";
    const qreal along = vertical ? s.height() : s.width();
    const qreal len = island ? along * 0.42 : along - 2 * inset;
    const qreal start = (along - len) / 2;
    if (edge == "bottom")
        return QRectF(s.left() + start, s.bottom() - inset - thick, len, thick);
    if (edge == "left")
        return QRectF(s.left() + inset, s.top() + start, thick, len);
    if (edge == "right")
        return QRectF(s.right() - inset - thick, s.top() + start, thick, len);
    return QRectF(s.left() + start, s.top() + inset, len, thick);
}

void BarPlacer::aim(const QString &edge, bool animate) {
    m_aim = edge;
    const QRectF r = barRect(edge);
    const qreal v[] = {r.x(), r.y(), r.width(), r.height()};
    Spring *s[] = {&m_x, &m_y, &m_w, &m_h};
    for (int i = 0; i < 4; ++i) {
        if (animate)
            s[i]->setTarget(v[i]);
        else
            s[i]->snap(v[i]);
    }
}

void BarPlacer::setEdge(const QString &edge) {
    m_edge = edge;
    aim(edge, isVisible());
}

void BarPlacer::setBarStyle(const QString &style) {
    m_style = style;
    aim(m_aim, isVisible());
}

void BarPlacer::resizeEvent(QResizeEvent *event) {
    Tactile::resizeEvent(event);
    aim(m_aim, false);
}

QString BarPlacer::nearest(QPointF pos) const {
    const QRectF s = screenRect();
    const qreal d[] = {pos.y() - s.top(), s.bottom() - pos.y(), (pos.x() - s.left()) * 10 / 16,
                       (s.right() - pos.x()) * 10 / 16};
    const char *names[] = {"top", "bottom", "left", "right"};
    int best = 0;
    for (int i = 1; i < 4; ++i)
        if (d[i] < d[best])
            best = i;
    return names[best];
}

void BarPlacer::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF s = screenRect();
    const qreal rad = qMax<qreal>(3, st.radius() * 0.6);

    // The screen: a little wallpaper of Prism light.
    st.shadow(p, s, rad, 0.3);
    QLinearGradient wall(s.topLeft(), s.bottomRight());
    wall.setColorAt(0, Style::mix(st.ground(), st.spectrum(4), 0.35));
    wall.setColorAt(0.55, Style::mix(st.ground(), st.spectrum(5), 0.25));
    wall.setColorAt(1, Style::mix(st.ground(), st.spectrum(1), 0.3));
    p.setPen(QPen(st.line(), 1));
    p.setBrush(wall);
    p.drawRoundedRect(s, rad, rad);

    // The other edges glow faintly while dragging, the aimed one brightly.
    if (m_dragging) {
        for (const char *name : {"top", "bottom", "left", "right"}) {
            const QString edge = QString::fromLatin1(name);
            QRectF r = barRect(edge);
            p.setPen(QPen(Style::alpha(st.accent(), edge == m_aim ? 0.0 : 0.45), 1, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r, 3, 3);
        }
    }

    // A couple of windows, so it reads as a desktop.
    const QRectF bar(m_x.value(), m_y.value(), m_w.value(), m_h.value());
    QRectF work = s.adjusted(10, 10, -10, -10);
    if (m_aim == "top")
        work.setTop(barRect("top").bottom() + 6);
    else if (m_aim == "bottom")
        work.setBottom(barRect("bottom").top() - 6);
    else if (m_aim == "left")
        work.setLeft(barRect("left").right() + 6);
    else
        work.setRight(barRect("right").left() - 6);
    p.setPen(QPen(st.line(), 1));
    p.setBrush(Style::alpha(st.paperHi(), 0.92));
    p.drawRoundedRect(QRectF(work.left(), work.top(), work.width() * 0.58, work.height()), 2, 2);
    p.drawRoundedRect(QRectF(work.left() + work.width() * 0.6, work.top(), work.width() * 0.4, work.height()), 2,
                      2);

    // The bar itself, lifting while held.
    const qreal lift = qMax(m_press.value(), m_hover.value() * 0.4);
    st.shadow(p, bar, 3, 0.2 + lift * 0.8);
    p.setPen(Qt::NoPen);
    p.setBrush(Style::mix(st.paperHi(), st.accent(), 0.18 + 0.25 * lift));
    const qreal br = m_style == "island" ? qMin(bar.width(), bar.height()) / 2 : 3;
    p.drawRoundedRect(bar, br, br);
    // Three dots: something to grab.
    p.setBrush(st.accent());
    const bool vertical = bar.height() > bar.width();
    for (int i = -1; i <= 1; ++i) {
        const QPointF c = bar.center() + (vertical ? QPointF(0, i * 6) : QPointF(i * 6, 0));
        p.drawEllipse(c, 1.8, 1.8);
    }
    if (hasFocus() && keyboardFocus())
        st.focusRing(p, bar, br);
}

void BarPlacer::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton)
        return;
    m_dragging = true;
    m_pointer = event->position();
    m_press.setTarget(1);
    setCursor(Qt::ClosedHandCursor);
    update();
}

void BarPlacer::mouseMoveEvent(QMouseEvent *event) {
    const QRectF bar(m_x.value(), m_y.value(), m_w.value(), m_h.value());
    if (!m_dragging) {
        setCursor(bar.adjusted(-6, -6, 6, 6).contains(event->position()) ? Qt::OpenHandCursor : Qt::PointingHandCursor);
        return;
    }
    m_pointer = event->position();
    const QString edge = nearest(m_pointer);
    if (edge != m_aim)
        aim(edge);
}

void BarPlacer::mouseReleaseEvent(QMouseEvent *event) {
    if (!m_dragging)
        return;
    m_dragging = false;
    m_press.setTarget(0);
    setCursor(Qt::OpenHandCursor);
    const QString edge = nearest(event->position());
    aim(edge);
    if (edge != m_edge) {
        m_edge = edge;
        Burst::from(this, barRect(edge).center());
        emit placed(edge);
    }
    update();
}

void BarPlacer::keyPressEvent(QKeyEvent *event) {
    QString edge;
    switch (event->key()) {
    case Qt::Key_Up: edge = "top"; break;
    case Qt::Key_Down: edge = "bottom"; break;
    case Qt::Key_Left: edge = "left"; break;
    case Qt::Key_Right: edge = "right"; break;
    default: Tactile::keyPressEvent(event); return;
    }
    aim(edge);
    if (edge != m_edge) {
        m_edge = edge;
        emit placed(edge);
    }
}
