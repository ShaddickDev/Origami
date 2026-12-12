#pragma once

#include <QWidget>

#include "motion.h"

// The base of every hand-drawn control: springs for hover, press and focus,
// so each control can lean in, squash and glow without its own bookkeeping,
// and a repaint whenever any of them moves.
class Tactile : public QWidget {
    Q_OBJECT

public:
    explicit Tactile(QWidget *parent = nullptr);

protected:
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    // Repaints whenever this spring moves.
    void follow(Spring *spring);
    bool keyboardFocus() const { return m_keyboardFocus; }

    Spring m_hover{this, 420, 30};
    Spring m_press{this, 700, 26};

private:
    bool m_keyboardFocus = false;
};

// Paper triangles thrown from a control when something is chosen. One
// overlay per window, transparent to the mouse; nothing runs when idle.
class Burst : public QWidget {
    Q_OBJECT

public:
    explicit Burst(QWidget *window);
    // Throws a burst from `at` in `source`'s coordinates, if bursts are on.
    static void from(QWidget *source, QPointF at);

protected:
    void paintEvent(QPaintEvent *) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Bit {
        QPointF pos, vel;
        qreal angle, spin, size, life;
        QColor color;
    };
    void tick();

    QList<Bit> m_bits;
    QTimer *m_timer;
};
