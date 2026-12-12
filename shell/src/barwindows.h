#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>

class BarView;
class OrigamiClient;
class QScreen;
class Settings;

// One bar per screen, as a layer-shell surface at the edge the Bar page
// chose. Bars come and go with screens, and re-anchor when the settings
// change shape or edge.
class BarWindows : public QObject {
    Q_OBJECT
    // origamid stops the bar through this when its module is turned off.
    Q_CLASSINFO("D-Bus Interface", "io.github.shaddickdev.Origami.Bar1")

public:
    BarWindows(OrigamiClient *client, Settings *settings, QObject *parent = nullptr);
    void start();

public slots:
    Q_SCRIPTABLE void Quit();

private:
    void add(QScreen *screen);
    void shape(BarView *bar, QScreen *screen);

    OrigamiClient *m_client;
    Settings *m_settings;
    QHash<QScreen *, QPointer<BarView>> m_bars;
};
