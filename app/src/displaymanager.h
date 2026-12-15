#pragma once

#include <QTimer>
#include <functional>
#include <memory>

#include "origamiclient.h"
#include "tactile.h"

class QLabel;
class QVBoxLayout;
class PaperButton;

// Displays as paper tiles where they sit: drag one and it snaps edge to edge
// against the others; click (or Tab and arrows) to pick one.
class DisplayArranger : public Tactile {
    Q_OBJECT

public:
    explicit DisplayArranger(OrigamiClient *client, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {560, 220}; }
    QSize minimumSizeHint() const override { return {280, 160}; }
    QString selected() const { return m_selected; }
    void select(const QString &name);
    // Where a display is drawn.
    QRectF tileRect(const QString &name) const;
    // Snaps a display moved to (x, y) against the others, in layout space.
    static QPoint snap(const QList<OrigamiClient::Display> &all, const QString &name, QPoint at);
    // The whole layout as Omarchy takes it, moved so it starts at 0,0.
    static QString layout(const QList<OrigamiClient::Display> &all);

signals:
    void selectedChanged(const QString &name);
    void arranged(const QString &layout);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    // Layout space to widget space.
    QTransform view() const;
    QString at(QPointF pos) const;

    OrigamiClient *m_client;
    QString m_selected, m_dragging;
    QList<OrigamiClient::Display> m_live;
    QPointF m_grab;
    QPointF m_offset;
    QRect m_target;
    void updateDrag(QPointF pos);
    void finishDrag(bool commit);
};

// A drop-down list, drawn by hand: shows the choice, and on a click (or
// Enter, Space or Alt+Down) drops a list of the rest under itself. Up and
// Down step through the choices without opening it.
class PaperDropdown : public Tactile {
    Q_OBJECT

public:
    struct Item {
        QString id, label, detail;
    };
    explicit PaperDropdown(QWidget *parent = nullptr);
    void setItems(const QList<Item> &items);
    void setCurrent(const QString &id);
    QString current() const { return m_current; }
    bool isOpen() const;
    void open();
    QWidget *popup() const { return m_popup; }
    QSize sizeHint() const override { return {300, 44}; }

signals:
    void picked(const QString &id);

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    friend class DropList;
    void choose(const QString &id);

    QList<Item> m_items;
    QString m_current;
    QWidget *m_popup = nullptr;
};

// A row of small choices, one lit: the scales, the rotations.
class ChipRow : public Tactile {
    Q_OBJECT

public:
    struct Chip {
        QString id, label;
    };
    explicit ChipRow(QWidget *parent = nullptr);
    void setChips(const QList<Chip> &chips);
    void setCurrent(const QString &id);
    QString current() const { return m_current; }
    QRectF chipRect(int index) const;
    QSize sizeHint() const override;

signals:
    void picked(const QString &id);

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QList<Chip> m_chips;
    QString m_current;
    int m_hot = -1;
};

// The Frames page's display manager: a card that drops down from a one-line
// summary to the arrangement and the chosen display's resolution and
// refresh, scale and rotation. Each change goes through Omarchy, which saves
// it for that monitor, and then asks to be kept: unanswered, it goes back by
// itself after a few seconds, so a mode the screen can't show undoes itself.
class DisplayManager : public QWidget {
    Q_OBJECT

public:
    explicit DisplayManager(OrigamiClient *client, QWidget *parent = nullptr);
    bool isOpen() const { return m_open; }
    void setOpen(bool open);
    // Seconds left to keep a change, or 0 when nothing waits.
    int countdown() const { return m_left; }
    void keep();
    void goBack();
    DisplayArranger *arranger() const { return m_arranger; }
    PaperDropdown *resolutions() const { return m_resolutions; }
    PaperDropdown *modes() const { return m_modes; }
    ChipRow *scales() const { return m_scales; }
    ChipRow *rotations() const { return m_rotations; }
    QWidget *header() const { return m_header; }
    // Scales that give this display a whole number of pixels each way.
    static QList<double> scalesFor(const OrigamiClient::Display &d);

signals:
    void said(const QString &message, bool problem);

private:
    void refresh();
    void change(const QString &what, const QString &value, const QString &before);
    const OrigamiClient::Display *chosen() const;
    QString summary() const;

    OrigamiClient *m_client;
    bool m_open = false;
    QWidget *m_header, *m_body;
    DisplayArranger *m_arranger;
    PaperDropdown *m_resolutions, *m_modes;
    ChipRow *m_scales, *m_rotations;
    QWidget *m_ask;
    QLabel *m_askText;
    QTimer m_tick;
    int m_left = 0;
    std::function<void()> m_undo;
    bool m_undoing = false;
    Spring m_drop{this, 256, 32};
};
