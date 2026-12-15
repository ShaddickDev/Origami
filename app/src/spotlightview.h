#pragma once

#include <QHash>
#include <QIcon>
#include <QLineEdit>
#include <memory>
#include <functional>

#include "search.h"
#include "tactile.h"

class OrigamiClient;
class PrismMark;
class LocalChat;

// Spotlight's panel, after the launchers people already know by heart: a
// search bar (with the kind being searched as a pill at its end), results
// in sections (suggestions when nothing's typed, a calculator card for a sum),
// and an action bar along the bottom saying what Enter does. Ctrl + K opens
// the selected result's other actions; Ctrl + Enter runs the second one.
// Up and Down pick, Tab changes the kind, Esc closes the actions, clears,
// then closes. The panel keeps one size, so nothing jumps while typing.
class SpotlightView : public Tactile {
    Q_OBJECT

public:
    SpotlightView(Search *search, OrigamiClient *client, Runner *runner, QWidget *parent = nullptr);

    std::function<QList<Hit>(const QString &)> settingsSearch;
    QSize sizeHint() const override;
    QLineEdit *field() const { return m_field; }
    const QList<Hit> &hits() const { return m_hits; }
    int current() const { return m_current; }
    // Where a result's row is now (empty when scrolled out of sight).
    QRectF rowRect(int index) const;
    // The kind pill at the end of the search bar: a click moves to the next.
    QRectF filterRect() const;
    // Section titles, in order, as shown.
    QStringList sections() const;
    // Opens fresh (empty, or with a query), with the panel unfolding.
    void open(const QString &query = {});
    // Runs a row: what Enter does on the current one.
    void runRow(int index);

    // The actions panel (Ctrl + K) for the current result.
    bool actionsOpen() const { return m_actionsOpen; }
    void setActionsOpen(bool open);
    QList<HitAction> shownActions() const;
    int currentAction() const { return m_action; }
    QRectF actionRect(int index) const;
    void runAction(int index);

signals:
    // Something ran, or Esc was pressed on an empty field: Spotlight can go.
    void finished();
    // The panel's size or place may have changed.
    void resized();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool m_settingsOnly = false;
    // One line of the list: a section title or a result.
    struct Entry {
        QString section; // set for a title
        int hit = -1;
        qreal y = 0, h = 0;
    };
    void refresh();
    void layoutEntries();
    void select(int index);
    void stepKind(bool forward);
    // The Prism and the field beside the kind pill, whose width changes.
    void placeField();
    QIcon iconFor(const Hit &hit);
    QRectF listRect() const;
    QRectF footerRect() const;
    void paintRow(QPainter &p, const Hit &hit, const QRectF &r, bool current);
    void paintCalc(QPainter &p, const Hit &hit, const QRectF &r, bool current);
    void paintActions(QPainter &p);
    static void paintKeys(QPainter &p, const QStringList &keys, qreal right, qreal centerY);
    static qreal keysWidth(const QStringList &keys);

    Search *m_search;
    OrigamiClient *m_client;
    Runner *m_runner;
    QLineEdit *m_field;
    LocalChat *m_chat;
    PrismMark *m_mark;
    QList<Hit> m_hits;
    QList<Entry> m_entries;
    qreal m_scroll = 0, m_contentH = 0;
    int m_current = 0, m_hover = -1;
    bool m_actionsOpen = false;
    QString m_actionFilter;
    int m_action = 0, m_actionHover = -1;
    QHash<QString, QIcon> m_icons;
    Spring m_open{this, 260, 26};
    Spring m_slide{this, 420, 30};
    Spring m_rise{this, 300, 24};
    Spring m_pop{this, 420, 28};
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
