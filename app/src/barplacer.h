#pragma once

#include "tactile.h"

// Where the bar goes, chosen by putting it there: grab the bar on the little
// screen and drag it; it flies to the nearest edge as you go and settles when
// you let go. The arrow keys send it to an edge too.
class BarPlacer : public Tactile {
    Q_OBJECT

public:
    explicit BarPlacer(QWidget *parent = nullptr);
    QString edge() const { return m_edge; }
    void setEdge(const QString &edge);
    // strip, island or floating: changes the bar's shape on the screen.
    void setBarStyle(const QString &style);
    QRectF screenRect() const;
    QRectF barRect(const QString &edge) const;
    QSize sizeHint() const override { return {300, 200}; }

signals:
    void placed(const QString &edge);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QString nearest(QPointF pos) const;
    void aim(const QString &edge, bool animate = true);

    QString m_edge = "top", m_aim = "top", m_style = "strip";
    Spring m_x{this}, m_y{this}, m_w{this}, m_h{this};
    bool m_dragging = false;
    QPointF m_pointer;
};
