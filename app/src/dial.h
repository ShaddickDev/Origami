#pragma once

#include "tactile.h"

// A clean, modern horizontal slider. Click anywhere on the track or drag to
// adjust; hold Shift for fine precision, or use the arrow keys / mouse wheel.
class Dial : public Tactile {
    Q_OBJECT

public:
    explicit Dial(QWidget *parent = nullptr);

    void setRange(int min, int max);
    void setStep(int step) { m_step = qMax(1, step); }
    void setUnit(const QString &unit);
    QString unit() const { return m_unit; }
    int value() const { return m_value; }
    int minimum() const { return m_min; }
    int maximum() const { return m_max; }
    // Moves without telling anyone (for a change that came from elsewhere).
    void setValue(int value);
    QSize sizeHint() const override { return {200, 28}; }

signals:
    // While dragging, too: the settings coalesce a drag into one undo step.
    void valueChanged(int value);
    // Fired on any value or unit update (including setValue) so labels stay synced.
    void displayChanged();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    qreal trackStart() const;
    qreal trackEnd() const;
    qreal posFor(qreal value) const;
    qreal valueAt(qreal x) const;
    int snapped(qreal value) const;
    void choose(int value, qreal velocity = 0);

    Spring m_shown{this, 420, 32};
    int m_min = 0, m_max = 100, m_step = 1, m_value = 0;
    QString m_unit;
    bool m_dragging = false;
    qreal m_raw = 0;
    QPointF m_lastPos;
};
