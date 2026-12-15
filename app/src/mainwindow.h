#pragma once

#include <QWidget>

class HelpOverlay;
class OrigamiClient;
class PageStack;
class Rail;
class Settings;
class Catalog;
class Search;
class SpotlightOverlay;
class Runner;
class Toast;

// The window: the Prism and the page rail down the side, the pages beside
// them, and the overlays (paper bursts, the undo toast, the shortcut help).
class MainWindow : public QWidget {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.shaddickdev.Origami.App1")

public:
    MainWindow(Settings *settings, OrigamiClient *client, QWidget *parent = nullptr);

    int page() const;
    void goTo(int index);
    QString pageId(int index) const;
    QString currentTab() const;
    int pageCount() const;
    Toast *toast() const { return m_toast; }
    HelpOverlay *help() const { return m_help; }
    Rail *rail() const { return m_rail; }
    PageStack *pages() const { return m_pages; }
    // Spotlight over the app, made the first time it opens.
    SpotlightOverlay *spotlight();
    // The app search, for tests that bring their own catalog.
    void setSearch(Search *search);

signals:
    void disableRequested();

public slots:
    // Rebuilds every page in the current language.
    void retranslate();
    void undo();
    void redo();
    // Turns to a page by its id ("bar"), and comes to the front: what
    // Spotlight's page results and `origami --page` ask for.
    Q_SCRIPTABLE bool ToggleSpotlight();
    Q_SCRIPTABLE void ShowPage(const QString &id);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *) override;

private:
    void applyPalette();
    void build();
    void remember();
    void travel(int step);

    Settings *m_settings;
    OrigamiClient *m_client;
    Rail *m_rail = nullptr;
    PageStack *m_pages = nullptr;
    QStringList m_history;
    int m_cursor = -1;
    bool m_navigating = false;
    Toast *m_toast = nullptr;
    HelpOverlay *m_help = nullptr;
    QStringList m_ids;
    bool m_quiet = false;
    // The theme to go back to when the last thing done was putting one on.
    QString m_themeBefore;
    Catalog *m_catalog = nullptr;
    Search *m_search = nullptr;
    Runner *m_runner = nullptr;
    SpotlightOverlay *m_spotlight = nullptr;
};
