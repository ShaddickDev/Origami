#pragma once

#include <QHash>
#include <QIcon>
#include <QLineEdit>
#include <memory>

#include "search.h"
#include "tactile.h"

class OrigamiClient;
class PrismMark;

// Spotlight's panel: a search field with the Prism, the prefixes as chips
// (click one, or Tab, to search just that kind), and the results, which rise
// in one after another as you type. Up and Down pick, Enter runs, Ctrl+1–9
// runs that row, Esc clears and then closes.
class SpotlightView : public Tactile {
    Q_OBJECT

public:
    SpotlightView(Search *search, OrigamiClient *client, Runner *runner, QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QLineEdit *field() const { return m_field; }
    const QList<Hit> &hits() const { return m_hits; }
    int current() const { return m_current; }
    QRectF rowRect(int index) const;
    QRectF chipRect(int index) const;
    // Opens fresh (empty, or with a query), with the panel unfolding.
    void open(const QString &query = {});
    // Runs a row: what Enter does on the current one.
    void runRow(int index);

signals:
    // Something ran, or Esc was pressed on an empty field: Spotlight can go.
    void finished();
    // The panel's height changed with its results.
    void resized();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void refresh();
    void select(int index);
    QIcon iconFor(const Hit &hit);
    int visibleRows() const;

    Search *m_search;
    OrigamiClient *m_client;
    Runner *m_runner;
    QLineEdit *m_field;
    PrismMark *m_mark;
    QList<Hit> m_hits;
    int m_current = 0, m_hover = -1, m_top = 0;
    QHash<QString, QIcon> m_icons;
    Spring m_open{this, 260, 26};
    Spring m_crease{this, 420, 30};
    QList<std::shared_ptr<Spring>> m_rise;
};

// Spotlight inside the app (Ctrl+K or /): the same panel over the window,
// which dims behind it. A click outside or Esc closes it.
class SpotlightOverlay : public QWidget {
    Q_OBJECT

public:
    SpotlightOverlay(SpotlightView *view, QWidget *window);
    void setOpen(bool open, const QString &query = {});
    bool isOpen() const { return m_open; }
    SpotlightView *view() const { return m_view; }

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void place();

    SpotlightView *m_view;
    bool m_open = false;
    Spring m_fade{this, 320, 28};
};
