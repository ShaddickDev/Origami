#include "prismmark.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

#include "style.h"

PrismMark::PrismMark(QWidget *parent) : Tactile(parent), m_svg(QStringLiteral(":/origami.svg")) {
    for (Spring *s : {&m_yaw, &m_pitch, &m_spin})
        follow(s);
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("Prism"));
}

void PrismMark::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const qreal side = qMin(width(), height()) * (1 - 0.06 * m_press.value());
    QTransform t;
    t.translate(width() / 2.0, height() / 2.0);
    t.rotate(m_yaw.value() + m_spin.value(), Qt::YAxis, 300);
    t.rotate(m_pitch.value(), Qt::XAxis, 300);
    p.setTransform(t);
    m_svg.render(&p, QRectF(-side / 2, -side / 2, side, side));
}

void PrismMark::mouseMoveEvent(QMouseEvent *event) {
    const QPointF d = event->position() - QPointF(width() / 2.0, height() / 2.0);
    m_yaw.setTarget(qBound(-1.0, d.x() / (width() / 2.0), 1.0) * 28);
    m_pitch.setTarget(-qBound(-1.0, d.y() / (height() / 2.0), 1.0) * 22);
}

void PrismMark::leaveEvent(QEvent *event) {
    Tactile::leaveEvent(event);
    m_yaw.setTarget(0);
    m_pitch.setTarget(0);
}

void PrismMark::mousePressEvent(QMouseEvent *) {
    m_spin.fling(m_spin.target() + 360, 900);
    Burst::from(this, rect().center());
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
