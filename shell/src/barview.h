#pragma once

#include <QTimer>
#include <memory>

#include "origamiclient.h"
#include "tactile.h"

class Settings;

// Origami's bar, drawn by hand: the Prism (opens the app), this screen's
// workspaces with an accent tab that slides to the active one, the focused
// window's title, and the clock. It takes its shape (strip, island,
// floating), edge and glass from the Bar and Glass pages, live.
class BarView : public Tactile {
    Q_OBJECT

public:
    BarView(OrigamiClient *client, Settings *settings, const QString &monitor, QWidget *parent = nullptr);

    QString edge() const;
    QString barStyle() const;
    bool vertical() const;
    // Across the bar.
    int thickness() const;
    // Along the bar, for an island: just its contents.
    int contentLength() const;
    // How much room the bar needs in its window, gap included.
    QSize wanted(const QSize &screen) const;
    // Off the edge it's anchored to: 0 for a strip.
    int gap() const;

    // Where things are, for tests.
    QRectF panel() const;
    QRectF prismRect() const;
    QRectF chipRect(const QString &workspace) const;
    QString title() const;
    // While tucked away, only a sliver at the edge is there.
    bool tucked() const { return m_reveal.target() < 0.5; }
    void setMonitor(const QString &monitor);

signals:
    // The window should resize and re-anchor.
    void shapeChanged();
    void openApp();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    struct Chip {
        QString id, name;
        bool active = false;
        int windows = 0;
    };
    QList<Chip> chips() const;
    qreal chipLength(const Chip &c) const;
    QRectF along(qreal start, qreal length) const;
    void syncActive(bool animate);
    void tick();
    QString clock() const;
    void updateMask();

    OrigamiClient *m_client;
    Settings *m_settings;
    QString m_monitor;
    Spring m_tab{this, 340, 26};
    Spring m_tabLen{this, 340, 26};
    Spring m_reveal{this, 300, 28};
    QTimer m_clock, m_tuck;
    QString m_hot, m_pressed;
};
