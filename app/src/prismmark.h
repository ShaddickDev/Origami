#pragma once

#include <QSvgRenderer>

#include "tactile.h"

// The Prism, Origami's mark. It turns to look at the pointer, and a click
// spins it round once.
class PrismMark : public Tactile {
    Q_OBJECT

public:
    explicit PrismMark(QWidget *parent = nullptr);
    QSize sizeHint() const override { return {56, 56}; }

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QSvgRenderer m_svg;
    Spring m_yaw{this, 160, 14}, m_pitch{this, 160, 14}, m_spin{this, 90, 11};
};

// A button made of paper: it squashes when pressed. `accent` fills it.
class PaperButton : public Tactile {
    Q_OBJECT

public:
    explicit PaperButton(const QString &text, bool accent = false, QWidget *parent = nullptr);
    void setText(const QString &text);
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
