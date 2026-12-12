#pragma once

#include <QWidget>

#include "chrome.h"
#include "origamiclient.h"
#include "settings.h"

class ChipRow;
class Ink;
class PaperDropdown;
class QLineEdit;

// The monospace font and the icon set, picked through Omarchy.
class AroundTheme : public QWidget {
    Q_OBJECT

public:
    explicit AroundTheme(OrigamiClient *client, QWidget *parent = nullptr);
    PaperDropdown *font() const { return m_font; }
    PaperDropdown *icons() const { return m_icons; }

signals:
    void said(const QString &message, bool problem);

private:
    OrigamiClient *m_client;
    PaperDropdown *m_font, *m_icons;
};

// A day theme and a night theme, and when each starts.
class DayAndNight : public QWidget {
    Q_OBJECT

public:
    DayAndNight(Settings *settings, OrigamiClient *client, QWidget *parent = nullptr);

private:
    void refreshThemes();
    Settings *m_settings;
    OrigamiClient *m_client;
    PaperDropdown *m_day, *m_night;
    QLineEdit *m_dayStarts, *m_nightStarts;
    QWidget *m_details;
};

// The background moving on through the theme's pictures: off, or every so often.
class Slideshow : public QWidget {
    Q_OBJECT

public:
    explicit Slideshow(Settings *settings, QWidget *parent = nullptr);
    ChipRow *every() const { return m_every; }

private:
    ChipRow *m_every;
};

// Whole setups, saved under a name and put on again.
class ProfileList : public QWidget {
    Q_OBJECT

public:
    explicit ProfileList(OrigamiClient *client, QWidget *parent = nullptr);
    QLineEdit *name() const { return m_name; }

signals:
    void said(const QString &message, bool problem);

private:
    void refresh();
    OrigamiClient *m_client;
    QLineEdit *m_name;
    QWidget *m_rows;
};
