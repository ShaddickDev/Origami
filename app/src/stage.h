#pragma once

#include "tactile.h"

// A miniature desktop that is also the control: drag the gutter between the
// windows to change the gaps between them, the margin at the screen's edge
// for the outer gap, and the handle on a window's corner for rounding.
// Hovering a part says what it is and how big it is.
class Stage : public Tactile {
    Q_OBJECT

public:
    enum Part { None, Inner, Outer, Corner };

    explicit Stage(QWidget *parent = nullptr);
    void setGapsIn(int px);
    void setGapsOut(int px);
    void setRounding(int px);
    void setBorder(int px);
    int gapsIn() const { return m_in; }
    int gapsOut() const { return m_out; }
    int rounding() const { return m_round; }

    // The real desktop is 1920×1200; this is how big it's drawn.
    qreal scale() const;
    QRectF screenRect() const;
    QList<QRectF> windowRects() const;
    Part partAt(QPointF pos) const;
    QPointF cornerHandle() const;
    QSize sizeHint() const override { return {520, 330}; }

signals:
    void gapsInChanged(int px);
    void gapsOutChanged(int px);
    void roundingChanged(int px);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QList<QRectF> layout(qreal in, qreal out) const;

    int m_in = 5, m_out = 10, m_round = 0, m_border = 2;
    Spring m_inShown{this}, m_outShown{this}, m_roundShown{this}, m_borderShown{this}, m_glow{this, 300, 26};
    Part m_hoverPart = None, m_dragPart = None;
    QPointF m_grab;
    int m_grabValue = 0;
    bool m_vertical = true;
};

// Glass over a bright desktop, frosted, liquid or clear, at the blur and
// clarity chosen. Drag the pane around to see it bend the light.
class GlassPreview : public Tactile {
    Q_OBJECT

public:
    explicit GlassPreview(QWidget *parent = nullptr);
    void setGlass(bool enabled, const QString &style, int blur, int opacity,
                  int bend = 65, int shine = 85, int dispersion = 45, int depth = 16, int tint = 18);
    QSize sizeHint() const override { return {520, 260}; }

    // A box blur (three passes come close to a Gaussian), on premultiplied ARGB.
    static QImage blurred(const QImage &image, int radius);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QImage backdrop() const;
    QRectF pane() const;

    QString m_wallpaper;
    qreal m_bend = 0.65, m_shine = 0.85, m_dispersion = 0.45, m_tint = 0.18;
    int m_depth = 16;
    bool m_enabled = true;
    QString m_style = "frosted";
    int m_blur = 12, m_opacity = 85;
    Spring m_px{this, 220, 20}, m_py{this, 220, 20};
    mutable QImage m_back, m_blurred;
    mutable int m_blurredRadius = -1;
    bool m_dragging = false;
    QPointF m_grab;
};
