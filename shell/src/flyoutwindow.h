#pragma once

#include <QWidget>

#include "motion.h"

class FlyoutView;
class OrigamiClient;
class Settings;

// The flyout's surface: the whole screen, lightly dimmed, with the picker
// dropping out of the Island (when active) or along the bottom. A click outside
// closes it. Hidden until shown.
class FlyoutWindow : public QWidget {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.shaddickdev.Origami.Flyout1")

public:
    FlyoutWindow(FlyoutView *view, OrigamiClient *client, Settings *settings, bool layerShell, QWidget *parent = nullptr);
    QRect panelRect() const;
    bool dropsFromIsland() const;
    void setKeyStatus(const QString &status) { m_keyStatus = status; }

public slots:
    Q_SCRIPTABLE void Toggle();
    // "themes" or "wallpapers".
    Q_SCRIPTABLE void Show(const QString &tab);
    Q_SCRIPTABLE void Hide();
    Q_SCRIPTABLE void Quit();
    Q_SCRIPTABLE QString KeyStatus();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    FlyoutView *m_view;
    OrigamiClient *m_client;
    Settings *m_settings;
    bool m_layerShell;
    QString m_keyStatus;
    Spring m_dim{this, 260, 28};
};
