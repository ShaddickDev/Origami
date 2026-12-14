#pragma once

#include <QLabel>
#include <QTimer>
#include <functional>

#include "motion.h"

class Dial;
class FoldSwitch;

// Text in one of the three ink strengths, following the theme.
class Ink : public QLabel {
    Q_OBJECT

public:
    enum Tone { Strong, Soft, Faint };
    Ink(const QString &text, qreal size, int weight = QFont::Normal, Tone tone = Strong, QWidget *parent = nullptr);

protected:
    void changeEvent(QEvent *event) override;

private:
    void restyle();
    qreal m_size;
    int m_weight;
    Tone m_tone;
};

// A sheet of paper that holds a group of controls.
class Card : public QWidget {
    Q_OBJECT

public:
    explicit Card(QWidget *parent = nullptr);

protected:
    void paintEvent(QPaintEvent *) override;
};

// A setting that is on or off: what it does, and a fold switch. Clicking
// anywhere on the row folds the switch.
class FoldRow : public Card {
    Q_OBJECT

public:
    FoldRow(const QString &title, const QString &detail, QWidget *parent = nullptr);
    FoldSwitch *fold() const { return m_fold; }

protected:
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    FoldSwitch *m_fold;
};

// A horizontal slider with its label and live value readout.
class DialCard : public QWidget {
    Q_OBJECT

public:
    DialCard(const QString &title, QWidget *parent = nullptr);
    Dial *dial() const { return m_dial; }

private:
    Dial *m_dial;
    Ink *m_reading;
};

// Switches pages by folding the old one away from its top edge.
class PageStack : public QWidget {
    Q_OBJECT

public:
    explicit PageStack(QWidget *parent = nullptr);
    void addPage(QWidget *page);
    void clear();
    void setCurrent(int index);
    int current() const { return m_current; }
    int count() const { return int(m_pages.size()); }
    QWidget *page(int index) const { return m_pages.value(index); }

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QList<QWidget *> m_pages;
    int m_current = -1;
    QWidget *m_overlay;
    QPixmap m_old;
    Spring m_t{this, 170, 24};
};

// The note at the bottom after a change: what changed, and Undo.
class Toast : public QWidget {
    Q_OBJECT

public:
    explicit Toast(QWidget *window);
    // With an undo, the toast offers an Undo button that runs it.
    void say(const QString &text, std::function<void()> undo = {}, bool warning = false);
    QString text() const { return m_text; }
    bool showing() const { return m_shown.target() > 0.5; }

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void place();
    QRectF undoRect() const;

    QString m_text;
    std::function<void()> m_undo;
    bool m_undoable = false, m_warning = false;
    Spring m_shown{this, 360, 26};
    QTimer m_hide;
};

// Every shortcut, over the window, on ?.
class HelpOverlay : public QWidget {
    Q_OBJECT

public:
    explicit HelpOverlay(QWidget *window);
    void setOpen(bool open);
    bool isOpen() const { return m_open; }

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override { setOpen(false); }
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool m_open = false;
    Spring m_fade{this, 320, 28};
};
