#pragma once

#include <QHash>
#include <QImage>
#include <QSet>
#include <QTimer>
#include <memory>

#include "origamiclient.h"
#include "tactile.h"

// Theme pictures, shrunk to card size off the GUI thread: a theme's
// preview.png is often several megabytes.
class Thumbs : public QObject {
    Q_OBJECT

public:
    static Thumbs &get();
    static bool isVideoFile(const QString &path);
    static QString resolveVideoThumb(const QString &videoPath, bool extractIfMissing = true);
    // The picture if it has loaded; otherwise starts loading it and returns null.
    QImage image(const QString &path);

signals:
    void loaded(const QString &path);

private:
    QHash<QString, QImage> m_images;
    QSet<QString> m_loading;
};

// How long the machine has been up, as three paper tiles (days, hours,
// minutes) that flip over when they change. It counts on by itself from
// when origamid said the machine started, waking once a minute and only
// while it's on screen.
class UptimeClock : public Tactile {
    Q_OBJECT

public:
    explicit UptimeClock(OrigamiClient *client, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {340, 176}; }
    QSize minimumSizeHint() const override { return {280, 176}; }
    // Days, hours and minutes as shown.
    QList<int> shown() const { return m_values; }

protected:
    void paintEvent(QPaintEvent *) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void tick();
    QList<int> now() const;

    OrigamiClient *m_client;
    QList<int> m_values, m_old;
    std::unique_ptr<Spring> m_flip[3];
    QTimer m_timer;
};

// Every Omarchy theme as a card with its picture and palette, on a shelf
// that scrolls sideways. Click one (or Enter) to wear it; Omarchy applies
// it, the same as from its own switcher.
class ThemeShelf : public Tactile {
    Q_OBJECT

public:
    explicit ThemeShelf(OrigamiClient *client, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {720, 196}; }
    QSize minimumSizeHint() const override { return {300, 196}; }
    QRectF cardRect(int index) const;
    int focusIndex() const { return m_focus; }

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void sync();
    int indexAt(QPointF pos) const;
    void scrollTo(qreal x, bool animate = true);
    void reveal(int index);
    qreal maxScroll() const;

    OrigamiClient *m_client;
    QList<std::shared_ptr<Spring>> m_lift;
    Spring m_scroll{this, 260, 30};
    // Turns the folding diamond on the card being applied; runs only then.
    QTimer m_spin;
    qreal m_angle = 0;
    int m_hot = -1, m_focus = 0, m_pressed = -1;
    QPointF m_pressPos;
    qreal m_pressScroll = 0;
    bool m_dragging = false;
};

// The theme on now: its picture, name and palette, and a button that puts
// on a different one at random.
class ThemeNow : public QWidget {
    Q_OBJECT

public:
    explicit ThemeNow(OrigamiClient *client, QWidget *parent = nullptr);

signals:
    // "Every theme" was pressed.
    void browse();

public:
    QSize sizeHint() const override { return {420, 150}; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    OrigamiClient *m_client;
};

class Settings;

// Home's quick tiles: one per part of Origami, each with its glyph, its name
// and how it is right now ("On · island", "Frosted"…). A click, or Enter on
// the focused one, goes to its page. Arrows move between them.
class QuickTiles : public Tactile {
    Q_OBJECT

public:
    QuickTiles(Settings *settings, OrigamiClient *client, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {300, 96}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QStringList ids() const;
    QRectF tileRect(int index) const;
    // A tile's line about how it is now.
    QString state(const QString &id) const;

signals:
    void chosen(const QString &id);

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    int columns(int width) const;
    int at(QPointF pos) const;

    Settings *m_settings;
    OrigamiClient *m_client;
    int m_hot = -1, m_focus = 0;
};
