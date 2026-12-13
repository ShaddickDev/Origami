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
    void setBarWidth(int percent);
    void setBarThickness(int px);
    void setIslandOffset(int percent);
    QRectF screenRect() const;
    QRectF barRect(const QString &edge) const;
    QSize sizeHint() const override { return {300, 200}; }

signals:
    void placed(const QString &edge);
    void islandOffsetChanged(int percent);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QString nearest(QPointF pos) const;
    int offsetFor(const QString &edge, QPointF pos) const;
    void aim(const QString &edge, bool animate = true);

    QString m_edge = "top", m_aim = "top", m_style = "strip";
    int m_widthPct = 100;
    int m_thicknessPx = 36;
    int m_islandOffset = 50;
    Spring m_x{this}, m_y{this}, m_w{this}, m_h{this};
    bool m_dragging = false;
    QPointF m_pointer;
};
