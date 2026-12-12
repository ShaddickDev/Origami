#pragma once

#include <QWidget>

class HelpOverlay;
class OrigamiClient;
class PageStack;
class Rail;
class Settings;
class Toast;

// The window: the Prism and the page rail down the side, the pages beside
// them, and the overlays (paper bursts, the undo toast, the shortcut help).
class MainWindow : public QWidget {
    Q_OBJECT

public:
    MainWindow(Settings *settings, OrigamiClient *client, QWidget *parent = nullptr);

    int page() const;
    void goTo(int index);
    QString pageId(int index) const;
    int pageCount() const;
    Toast *toast() const { return m_toast; }
    HelpOverlay *help() const { return m_help; }
    Rail *rail() const { return m_rail; }
    PageStack *pages() const { return m_pages; }

public slots:
    // Rebuilds every page in the current language.
    void retranslate();
    void undo();
    void redo();

protected:
    void paintEvent(QPaintEvent *) override;

private:
    void applyPalette();
    void build();

    Settings *m_settings;
    OrigamiClient *m_client;
    Rail *m_rail;
    PageStack *m_pages;
    Toast *m_toast;
    HelpOverlay *m_help;
    QStringList m_ids;
    bool m_quiet = false;
    // The theme to go back to when the last thing done was putting one on.
    QString m_themeBefore;
};
