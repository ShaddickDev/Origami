#pragma once

#include <QObject>

class OrigamiClient;
class QWidget;
class Settings;

// Each page of the app, built from the controls and bound to the settings
// both ways: a control changes its setting, and an undo moves the control.
class Pages : public QObject {
    Q_OBJECT

public:
    static QWidget *home(OrigamiClient *client);
    static QWidget *bar(Settings *settings, OrigamiClient *client);
    static QWidget *windows(Settings *settings);
    static QWidget *glass(Settings *settings);
    static QWidget *interface(Settings *settings);
    // A page whose module hasn't landed yet: what it will do.
    static QWidget *soon(const QString &id, const QString &title, const QString &promise);
};
