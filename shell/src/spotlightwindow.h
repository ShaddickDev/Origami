#pragma once

#include <QWidget>

#include "motion.h"

class OrigamiClient;
class Settings;
class SpotlightView;

// Spotlight's surface: the whole screen, dimmed, with the panel either
// dropping out of an island bar at the top or in the middle. A click
// outside the panel closes it. Hidden (and so taking no keys) until shown.
class SpotlightWindow : public QWidget {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.shaddickdev.Origami.Spotlight1")

public:
    SpotlightWindow(SpotlightView *view, OrigamiClient *client, Settings *settings, bool layerShell, QWidget *parent = nullptr);
    // Where the panel goes in a screen this size.
    QRect panelRect() const;
    // Whether it drops out of the island bar rather than sitting centred.
    bool dropsFromIsland() const;

public slots:
    Q_SCRIPTABLE void Toggle();
    Q_SCRIPTABLE void Show(const QString &query);
    Q_SCRIPTABLE void Hide();
    Q_SCRIPTABLE void Quit();
    // How its key is doing: bound, taken (and by what), or no Hyprland.
    Q_SCRIPTABLE QString KeyStatus();

public:
    void setKeyStatus(const QString &status) { m_keyStatus = status; }

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void place();

    SpotlightView *m_view;
    OrigamiClient *m_client;
    Settings *m_settings;
    bool m_layerShell;
    QString m_keyStatus;
    Spring m_dim{this, 260, 28};
};
