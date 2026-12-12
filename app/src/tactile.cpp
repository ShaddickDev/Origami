#include "tactile.h"

#include <QFocusEvent>
#include <QPainter>
#include <QRandomGenerator>
#include <QTimer>
#include <QtMath>

#include "style.h"

Tactile::Tactile(QWidget *parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_Hover);
    follow(&m_hover);
    follow(&m_press);
}

void Tactile::follow(Spring *spring) {
    connect(spring, &Spring::changed, this, qOverload<>(&QWidget::update));
}

void Tactile::enterEvent(QEnterEvent *event) {
    m_hover.setTarget(1);
    QWidget::enterEvent(event);
}

void Tactile::leaveEvent(QEvent *event) {
    m_hover.setTarget(0);
    QWidget::leaveEvent(event);
}

void Tactile::focusInEvent(QFocusEvent *event) {
    // Only keyboard focus draws a ring; a click shouldn't leave one behind.
    m_keyboardFocus = event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason
                      || event->reason() == Qt::ShortcutFocusReason;
    update();
    QWidget::focusInEvent(event);
}

void Tactile::focusOutEvent(QFocusEvent *event) {
    m_keyboardFocus = false;
    update();
    QWidget::focusOutEvent(event);
}

Burst::Burst(QWidget *window) : QWidget(window), m_timer(new QTimer(this)) {
    setObjectName("burst");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    resize(window->size());
    window->installEventFilter(this);
    m_timer->setInterval(16);
    connect(m_timer, &QTimer::timeout, this, &Burst::tick);
    hide();
}

bool Burst::eventFilter(QObject *watched, QEvent *event) {
    if (watched == parent() && event->type() == QEvent::Resize)
        resize(parentWidget()->size());
    return false;
}

void Burst::from(QWidget *source, QPointF at) {
    if (!source || !Style::get().bursts())
        return;
    Burst *burst = source->window()->findChild<Burst *>("burst", Qt::FindDirectChildrenOnly);
    if (!burst)
        return;
    const QPointF origin = source->mapTo(source->window(), at);
    auto *rng = QRandomGenerator::global();
    for (int i = 0; i < 14; ++i) {
        const qreal a = rng->bounded(2 * M_PI);
        const qreal speed = 120 + rng->bounded(260.0);
        Bit bit;
        bit.pos = origin;
        bit.vel = QPointF(qCos(a) * speed, qSin(a) * speed - 160);
        bit.angle = rng->bounded(360.0);
        bit.spin = rng->generateDouble() * 1080 - 540;
        bit.size = 4 + rng->bounded(6.0);
        bit.life = 1.0;
        bit.color = Style::get().spectrum(i);
        burst->m_bits.append(bit);
    }
    burst->raise();
    burst->show();
    if (!burst->m_timer->isActive())
        burst->m_timer->start();
}

void Burst::tick() {
    const qreal dt = m_timer->interval() / 1000.0;
    for (Bit &b : m_bits) {
        b.vel += QPointF(0, 900 * dt);   // gravity
        b.vel *= 0.985;                  // air
        b.pos += b.vel * dt;
        b.angle += b.spin * dt;
        b.life -= dt / 0.75;
    }
    m_bits.removeIf([](const Bit &b) { return b.life <= 0; });
    if (m_bits.isEmpty()) {
        m_timer->stop();
        hide();
    }
    update();
}

void Burst::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    for (const Bit &b : m_bits) {
        p.save();
        p.translate(b.pos);
        p.rotate(b.angle);
        QColor c = b.color;
        c.setAlphaF(qBound<qreal>(0, b.life * 1.4, 1));
        p.setBrush(c);
        const qreal s = b.size;
        p.drawPolygon(QPolygonF({QPointF(-s, s * 0.6), QPointF(s, s * 0.6), QPointF(0, -s)}));
        p.restore();
    }
}
