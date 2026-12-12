#pragma once

#include <QElapsedTimer>

#include "tactile.h"

// On and off as a square of paper. Off, one corner is dog-eared; drag that
// corner and the paper folds under the pointer, showing the accent on its
// back. Fold it past halfway, or flick it, and it folds in half: on. A click,
// Space or Enter folds and unfolds it too.
class FoldSwitch : public Tactile {
    Q_OBJECT
    Q_PROPERTY(bool checked READ isChecked WRITE setChecked NOTIFY toggled)

public:
    explicit FoldSwitch(QWidget *parent = nullptr);

    bool isChecked() const { return m_checked; }
    void setChecked(bool checked);
    // As if clicked: folds or unfolds, and says so.
    void flip();
    // How far it's folded, 0 (flat) to 1 (in half); for tests.
    qreal fold() const { return m_fold.value(); }
    QSize sizeHint() const override { return {68, 68}; }

    // Where the fold puts the corner, for a square of side `side` folded
    // by `t` (0..1): the front of the paper, and the flap showing its back.
    static void geometry(qreal side, qreal t, QPolygonF *front, QPolygonF *flap);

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
    QRectF square() const;
    qreal rest() const;
    qreal foldAt(QPointF pos) const;
    void commit(bool checked);

    Spring m_fold{this, 380, 20};
    bool m_checked = false;
    bool m_dragging = false;
    QPointF m_pressPos;
    qreal m_lastFold = 0, m_flick = 0;
    QElapsedTimer m_moveClock;
};
