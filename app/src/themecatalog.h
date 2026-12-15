#pragma once

#include "wallpaperpage.h"

// A theme from the catalog: its preview (or, without one, its own colours),
// its name and author, and whether it's installed.
class CatalogTile : public WallTile {
    Q_OBJECT

public:
    CatalogTile(const OrigamiClient::CatalogTheme &theme, QWidget *parent = nullptr);
    const OrigamiClient::CatalogTheme &theme() const { return m_theme; }
    void setLocal(bool light, bool applying);
    void setInstalled(bool installed);
    void setInUse(bool inUse);
    void setChosen(bool chosen);

protected:
    void paintEvent(QPaintEvent *) override;

private:
    OrigamiClient::CatalogTheme m_theme;
    QImage m_preview;
    QString m_mode;
    bool m_applying = false;
    bool m_inUse = false, m_chosen = false;
};

// More themes, from omarchytheme.com's catalog: search by words and colour,
// pick one to see what it is and what else it does, then install it with
// Omarchy (which puts it on). Removing is offered for the ones installed
// from here.
class ThemeCatalog : public QWidget {
    Q_OBJECT

public:
    explicit ThemeCatalog(OrigamiClient *client, QWidget *parent = nullptr);
    TileGrid *results() const { return m_results; }
    QLineEdit *field() const { return m_field; }
    ChipRow *hues() const { return m_hues; }
    PaperButton *install() const { return m_install; }
    PaperButton *remove() const { return m_remove; }
    PaperButton *more() const { return m_more; }
    QWidget *detail() const { return m_detail; }
    QString warnings() const;
    QString status() const;
    void search();
    void choose(const QString &slug);
    // Under Advanced: the collections' palettes, beside the catalog.
    void setSourcesShown(bool shown);
    ChipRow *sources() const { return m_sources; }
    QString source() const { return m_source; }

signals:
    void said(const QString &message, bool problem);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void found(const OrigamiClient::CatalogPage &page, bool more);
    void ask(int page);
    void refreshDetail();
    CatalogTile *chosen() const;

    OrigamiClient *m_client;
    QLineEdit *m_field;
    ChipRow *m_hues, *m_sources;
    QString m_source;
    Ink *m_status, *m_name, *m_byline, *m_about, *m_warnings;
    TileGrid *m_results;
    QWidget *m_detail;
    PaperButton *m_install, *m_remove, *m_more;
    QString m_chosen, m_busy;
    bool m_searched = false;
    int m_page = 1, m_lastPage = 1;
};
