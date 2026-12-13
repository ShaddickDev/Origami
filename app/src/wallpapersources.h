#pragma once

#include <QMap>
#include <QWidget>

#include "origamiclient.h"

class ChipRow;
class Ink;
class PaperButton;
class QGridLayout;
class QLineEdit;
class QVBoxLayout;

// Dedicated Wallpaper Aggregators manager: enable/disable built-in sources,
// configure & clear API keys, customize Reddit subreddits / Wallhaven defaults,
// run live connection health checks, and add/remove local folder or HTTPS feed
// custom aggregators.
class WallpaperSourcesView : public QWidget {
    Q_OBJECT

public:
    explicit WallpaperSourcesView(OrigamiClient *client, QWidget *parent = nullptr);

signals:
    void said(const QString &message, bool problem);

private:
    void rebuild();

    OrigamiClient *m_client;
    QVBoxLayout *m_listLayout = nullptr;
    QMap<QString, Ink *> m_healthLabels;
    QMap<QString, QString> m_healthText;
    QLineEdit *m_customName = nullptr;
    QLineEdit *m_customLoc = nullptr;
    ChipRow *m_customKind = nullptr;
    PaperButton *m_browseBtn = nullptr;
};

// Unified multi-aggregator discovery view: search one source or all enabled
// aggregators together, filter by media/sort/categories/resolution/aspect,
// and preview, save to library, or apply from any aggregator consistently.
class UnifiedDiscoverView : public QWidget {
    Q_OBJECT

public:
    explicit UnifiedDiscoverView(OrigamiClient *client, QWidget *parent = nullptr);

signals:
    void said(const QString &message, bool problem);
    void openAggregators();

private:
    void rebuildSourceChips();
    void search(bool more);
    void rebuildGrid();
    void openPreview(const OrigamiClient::DiscoverItem &item);

    OrigamiClient *m_client;
    QLineEdit *m_query = nullptr;
    ChipRow *m_sourceChips = nullptr;
    ChipRow *m_mediaChips = nullptr;
    ChipRow *m_sortChips = nullptr;
    ChipRow *m_catChips = nullptr;
    ChipRow *m_resChips = nullptr;
    ChipRow *m_ratioChips = nullptr;
    QWidget *m_whFilters = nullptr;
    Ink *m_status = nullptr;
    QWidget *m_gridHost = nullptr;
    QGridLayout *m_grid = nullptr;
    PaperButton *m_moreBtn = nullptr;
    QList<OrigamiClient::DiscoverItem> m_items;
    QString m_seed;
    int m_page = 1;
    bool m_hasMore = false;
    bool m_busy = false;
    bool m_loadedOnce = false;
};
