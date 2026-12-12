#pragma once

#include <QHash>
#include <memory>

#include "origamiclient.h"
#include "tactile.h"

// Your desktop in miniature, live from origamid: each monitor with the
// windows it's showing, and its workspaces underneath. Click a window to
// focus it, click a workspace to go there, and drag a window onto a
// workspace to send it there. Everything glides when the desktop changes.
class DesktopMap : public Tactile {
    Q_OBJECT

public:
    explicit DesktopMap(OrigamiClient *client, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {640, 330}; }

    // Where things are drawn, for tests.
    QRectF monitorRect(const QString &name) const;
    QRectF chipRect(const QString &workspace) const;
    QRectF windowRect(const QString &id) const;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    struct Anim {
        std::unique_ptr<Spring> x, y, w, h, fade;
    };
    struct Hit {
        enum Kind { Nothing, Window, Chip } kind = Nothing;
        QString id;
    };
    void relayout(bool animate);
    Hit hitAt(QPointF pos) const;
    QRectF target(const OrigamiClient::Window &w) const;

    OrigamiClient *m_client;
    QHash<QString, QRectF> m_monitors, m_chips;
    QHash<QString, std::shared_ptr<Anim>> m_windows;
    QStringList m_order;
    Hit m_hover, m_pressed;
    bool m_dragging = false;
    QPointF m_pressPos, m_pointer;
    Spring m_dragLift{this, 380, 26};
};
