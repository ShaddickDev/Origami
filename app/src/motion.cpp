#include "motion.h"

#include <QtMath>

#include "style.h"

Spring::Spring(QObject *parent, qreal stiffness, qreal damping)
    : QObject(parent), m_stiffness(stiffness), m_damping(damping) {}

Spring::~Spring() { Animator::get().forget(this); }

bool Spring::moving() const { return !qFuzzyCompare(m_value + 1, m_target + 1) || qAbs(m_velocity) > 1e-4; }

void Spring::setTarget(qreal target) {
    m_target = target;
    if (Style::get().motion() == Motion::Off) {
        snap(target);
        return;
    }
    if (moving())
        Animator::get().wake(this);
}

void Spring::snap(qreal value) {
    const bool was = !qFuzzyCompare(m_value + 1, value + 1);
    m_value = m_target = value;
    m_velocity = 0;
    Animator::get().forget(this);
    if (was)
        emit changed(m_value);
    emit settled();
}

void Spring::fling(qreal target, qreal velocity) {
    m_velocity = velocity;
    setTarget(target);
}

void Spring::setParams(qreal stiffness, qreal damping) {
    m_stiffness = stiffness;
    m_damping = damping;
}

bool Spring::step(qreal dt) {
    qreal k = m_stiffness, c = m_damping;
    // Reduced motion: critically damped and quicker, so nothing overshoots.
    if (Style::get().motion() == Motion::Reduced) {
        k *= 1.6;
        c = 2 * qSqrt(k);
    }
    // Small fixed substeps keep a stiff spring stable on a slow frame.
    const qreal h = 1.0 / 240;
    for (qreal t = 0; t < dt; t += h) {
        const qreal step = qMin(h, dt - t);
        const qreal force = -k * (m_value - m_target) - c * m_velocity;
        m_velocity += force * step;
        m_value += m_velocity * step;
    }
    const qreal scale = qMax<qreal>(1, qAbs(m_target));
    if (qAbs(m_value - m_target) < 0.0005 * scale && qAbs(m_velocity) < 0.01 * scale) {
        m_value = m_target;
        m_velocity = 0;
        emit changed(m_value);
        emit settled();
        return false;
    }
    emit changed(m_value);
    return true;
}

Animator &Animator::get() {
    static Animator animator;
    return animator;
}

Animator::Animator() {
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(8);
    connect(&m_timer, &QTimer::timeout, this, &Animator::tick);
}

void Animator::wake(Spring *spring) {
    m_springs.insert(spring);
    if (!m_timer.isActive()) {
        m_clock.restart();
        m_timer.start();
    }
}

void Animator::forget(Spring *spring) {
    m_springs.remove(spring);
    if (m_springs.isEmpty())
        m_timer.stop();
}

void Animator::tick() {
    const qreal dt = qMin<qreal>(m_clock.restart() / 1000.0, 1.0 / 20);
    const QSet<Spring *> now = m_springs;
    for (Spring *s : now)
        if (m_springs.contains(s) && !s->step(dt))
            m_springs.remove(s);
    if (m_springs.isEmpty())
        m_timer.stop();
}

void Animator::finishAll() {
    while (!m_springs.isEmpty()) {
        const QSet<Spring *> now = m_springs;
        for (Spring *s : now)
            s->snap(s->target());
    }
}
