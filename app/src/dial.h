#pragma once

#include <QElapsedTimer>

#include "tactile.h"

// A level as a folded paper knob. Turn it by dragging round it (or up and
// down), spin it and let go to coast, scroll it, or use the arrow keys
// (Page Up/Down for big steps, Home/End for the ends). It always comes to rest
// on a whole step, and the ticks it passes light up.
class Dial : public Tactile {
    Q_OBJECT

public:
    explicit Dial(QWidget *parent = nullptr);

    void setRange(int min, int max);
    void setStep(int step) { m_step = qMax(1, step); }
    void setUnit(const QString &unit) { m_unit = unit; update(); }
    int value() const { return m_value; }
    int minimum() const { return m_min; }
    int maximum() const { return m_max; }
    // Moves without telling anyone (for a change that came from elsewhere).
    void setValue(int value);
    QSize sizeHint() const override { return {150, 150}; }

signals:
    // While turning, too: the settings coalesce a turn into one undo step.
    void valueChanged(int value);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    qreal angleOf(qreal value) const;
    qreal valueAt(QPointF pos) const;
    int snapped(qreal value) const;
    void choose(int value, qreal velocity = 0);

    Spring m_shown{this, 260, 22};
    int m_min = 0, m_max = 100, m_step = 1, m_value = 0;
    QString m_unit;
    bool m_dragging = false;
    qreal m_raw = 0, m_grabAngle = 0, m_grabValue = 0, m_speed = 0, m_lastRaw = 0;
    QPointF m_lastPos;
    QElapsedTimer m_clock;
};
