#pragma once

#include <QPixmap>
#include <QWidget>

#include "origamiclient.h"
#include "tactile.h"

class ChipRow;
class Ink;
class PaperButton;
class QLineEdit;

// One picture: its thumbnail, its size, and whether it's the background.
// Click, Enter or Space picks it; arrows move between tiles; Delete forgets a
// downloaded one.
class WallTile : public Tactile {
    Q_OBJECT

public:
    WallTile(const QString &id, const QString &thumb, QWidget *parent = nullptr);
    QString id() const { return m_id; }
    void setCaption(const QString &caption);
    void setCurrent(bool current);
    void setSaved(bool saved);
    void setBusy(bool busy);
    bool isCurrent() const { return m_current; }
    QSize sizeHint() const override { return {224, 150}; }

signals:
    void picked();
    void forget();
    void step(int dx, int dy);

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QString m_id, m_caption;
    QPixmap m_thumb;
    bool m_current = false, m_saved = false, m_busy = false;
};

// Tiles in rows as wide as there's room for.
class TileGrid : public QWidget {
    Q_OBJECT

public:
    explicit TileGrid(QWidget *parent = nullptr);
    void clear();
    void add(WallTile *tile);
    QList<WallTile *> tiles() const { return m_tiles; }
    WallTile *tile(const QString &id) const;
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override;
    QSize sizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *) override;

private:
    int columns(int width) const;
    void place();
    QList<WallTile *> m_tiles;
};

// The Wallpapers page: Wallhaven's safe-for-work pictures to search and
// pick from, the ones already downloaded, and (with a key) the user's own
// collections.
class WallpaperBrowser : public QWidget {
    Q_OBJECT

public:
    explicit WallpaperBrowser(OrigamiClient *client, QWidget *parent = nullptr);
    TileGrid *results() const { return m_results; }
    TileGrid *downloaded() const { return m_downloaded; }
    QLineEdit *field() const { return m_field; }
    ChipRow *sorts() const { return m_sorts; }
    ChipRow *collections() const { return m_collectionChips; }
    PaperButton *more() const { return m_more; }
    QString status() const;
    // Searches what the field and the sort say, from the first page.
    void search();

signals:
    void said(const QString &message, bool problem);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void found(const OrigamiClient::WallpaperPage &page, bool more);
    void refreshSaved();
    void refreshAccount();
    void markResults();

    OrigamiClient *m_client;
    QLineEdit *m_field, *m_user, *m_key;
    ChipRow *m_sorts, *m_collectionChips;
    Ink *m_status, *m_savedNote, *m_accountNote;
    TileGrid *m_results, *m_downloaded;
    PaperButton *m_more, *m_saveAccount, *m_forgetAccount;
    QWidget *m_savedSection;
    bool m_searched = false;
    // Where the next page comes from: a search, or a collection.
    int m_page = 1, m_lastPage = 1;
    qint64 m_collection = 0;
    QString m_seed;
};
