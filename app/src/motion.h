#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QSet>
#include <QTimer>

// A damped spring: the one source of motion in the app. Everything that moves
// (folds, dials, cards, pages) follows a spring toward a target, so a gesture
// can be interrupted or reversed mid-flight and still feel physical.
class Spring : public QObject {
    Q_OBJECT

public:
    explicit Spring(QObject *parent = nullptr, qreal stiffness = 300, qreal damping = 24);
    ~Spring() override;

    qreal value() const { return m_value; }
    qreal target() const { return m_target; }
    qreal velocity() const { return m_velocity; }
    bool moving() const;

    // Glides to `target`, or jumps there when motion is off.
    void setTarget(qreal target);
    // Jumps, with no motion (dragging, first layout).
    void snap(qreal value);
    // Starts from `velocity` toward the target (a flick, a spin).
    void fling(qreal target, qreal velocity);
    void setParams(qreal stiffness, qreal damping);

signals:
    void changed(qreal value);
    void settled();

private:
    friend class Animator;
    bool step(qreal dt);

    qreal m_value = 0, m_target = 0, m_velocity = 0;
    qreal m_stiffness, m_damping;
};

// Ticks every moving spring at the display's pace, and stops ticking the
// moment everything is still: no timer runs while the app is idle.
class Animator : public QObject {
    Q_OBJECT

public:
    static Animator &get();
    void wake(Spring *spring);
    void forget(Spring *spring);
    // Tests: finish every motion now.
    void finishAll();
    int active() const { return int(m_springs.size()); }

private:
    Animator();
    void tick();

    QSet<Spring *> m_springs;
    QTimer m_timer;
    QElapsedTimer m_clock;
};
