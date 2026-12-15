#pragma once

#include <QObject>
#include <functional>

class OrigamiClient;
class QWidget;
class Settings;

// Each page of the app, built from the controls and bound to the settings
// both ways: a control changes its setting, and an undo moves the control.
class Pages : public QObject {
    Q_OBJECT

public:
    // A quick landing page; `go` turns to another page by its id.
    static QWidget *home(Settings *settings, OrigamiClient *client, const std::function<void(const QString &)> &go, QWidget *searchPrompt = nullptr);
    // Organized system categories (multi-tabbed where a category holds several areas).
    static QWidget *appearance(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *wallpapers(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *colours(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *displays(OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *profiles(OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *shortcuts(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *apps(OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *lock(Settings *settings, OrigamiClient *client);
    static QWidget *general(Settings *settings, const std::function<void()> &disable);
    // Sub-tab navigation on tabbed category pages.
    static void onTabChanged(QWidget *page, const std::function<void()> &callback);
    static bool selectTab(QWidget *page, const QString &tabId);
    static QString currentTab(QWidget *page);
    static QWidget *activeTabWidget(QWidget *page);

    // Individual area builders (also used directly by unit tests).
    static QWidget *themes(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *bar(Settings *settings, OrigamiClient *client);
    static QWidget *frames(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *glass(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *interface(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    // GTK and Qt apps' colours, under Colours & Fonts.
    static QWidget *appColours(Settings *settings, OrigamiClient *client);
    static QWidget *spotlight(Settings *settings, OrigamiClient *client, const std::function<void()> &tryIt);
    static QWidget *shells(OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *soon(const QString &id, const QString &title, const QString &promise);
};
