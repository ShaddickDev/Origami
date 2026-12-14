#pragma once

#include <QElapsedTimer>
#include <QTimer>

#include "tactile.h"

// The Prism, Origami's mark: the iridescent origami diamond, turning on its
// axis with its colours drifting, a sheen sweeping over it and sparkles
// blooming on its ridges as they catch the light. It flaps (a burst of spin
// and a flash) when the pointer arrives, when clicked, and when the page
// turns. It turns only while showing and while motion is Full; with motion
// Reduced it rests and still flaps, and with motion Off it is still.
class PrismMark : public Tactile {
    Q_OBJECT

public:
    explicit PrismMark(QWidget *parent = nullptr);
    QSize sizeHint() const override { return {56, 56}; }
    // A burst of spin and a flash.
    void flap();
    qreal turn() const { return m_rot; }

    // Draws the mark into `box` at a moment of its turn: what the header,
    // Spotlight and the bar all show.
    struct Phase {
        qreal rot = 0.32, color = 0.08, sheen = 0.22, flash = 0;
    };
    static void paint(QPainter &p, const QRectF &box, const Phase &phase, bool lightTheme, const QColor &outline);

protected:
    void paintEvent(QPaintEvent *) override;
    void enterEvent(QEnterEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void tick();
    void restart();

    Phase m_phase;
    qreal m_rot = 0.32, m_boost = 0;
    QTimer m_frames;
    QElapsedTimer m_clock;
};

// A button made of paper: it squashes when pressed. `accent` fills it.
class PaperButton : public Tactile {
    Q_OBJECT

public:
    explicit PaperButton(const QString &text, bool accent = false, QWidget *parent = nullptr);
    void setText(const QString &text);
    void setAccent(bool accent);
    QSize sizeHint() const override;

signals:
    void clicked();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QString m_text;
    bool m_accent;
};
