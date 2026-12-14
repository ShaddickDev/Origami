#pragma once

#include <QElapsedTimer>

#include "tactile.h"

// A modern tactile pill toggle switch. Click, drag, or press Space/Enter to
// toggle with smooth spring motion.
class FoldSwitch : public Tactile {
    Q_OBJECT
    Q_PROPERTY(bool checked READ isChecked WRITE setChecked NOTIFY toggled)

public:
    explicit FoldSwitch(QWidget *parent = nullptr);

    bool isChecked() const { return m_checked; }
    void setChecked(bool checked);
    // As if clicked: toggles on or off, and says so.
    void flip();
    // How far it's toggled, 0 (off) to 1 (on); for tests.
    qreal fold() const { return m_fold.value(); }
    QSize sizeHint() const override { return {52, 30}; }

signals:
    void toggled(bool checked);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QRectF pillRect() const;
    qreal rest() const;
    qreal foldAt(QPointF pos) const;
    void commit(bool checked);

    Spring m_fold{this, 420, 28};
    bool m_checked = false;
    bool m_dragging = false;
    QPointF m_pressPos;
    qreal m_lastFold = 0, m_flick = 0;
    QElapsedTimer m_moveClock;
};
