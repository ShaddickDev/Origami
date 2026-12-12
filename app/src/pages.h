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
    static QWidget *home(Settings *settings, OrigamiClient *client, const std::function<void(const QString &)> &go);
    // Every Omarchy theme, to put on with a click.
    static QWidget *themes(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *bar(Settings *settings, OrigamiClient *client);
    // `say` puts a message in the toast (true when it's a problem).
    static QWidget *frames(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *glass(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *interface(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *lock(Settings *settings, OrigamiClient *client);
    // GTK and Qt apps' colours, on the Themes page.
    static QWidget *appColours(Settings *settings, OrigamiClient *client);
    // `tryIt` opens Spotlight over the app.
    static QWidget *spotlight(Settings *settings, OrigamiClient *client, const std::function<void()> &tryIt);
    // A page whose module hasn't landed yet: what it will do.
    static QWidget *wallpapers(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *shells(OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *shortcuts(Settings *settings, OrigamiClient *client, const std::function<void(const QString &, bool)> &say);
    static QWidget *soon(const QString &id, const QString &title, const QString &promise);
};
