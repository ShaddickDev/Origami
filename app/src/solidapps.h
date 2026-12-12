#pragma once

#include "chrome.h"

class Ink;
class OrigamiClient;
class PaperButton;
class PaperDropdown;
class QLineEdit;
class QVBoxLayout;
class Settings;

// Apps that stay solid while everything else is glass: by window class, each
// with a way to take it off the list, and added from the apps open now or by
// typing a class.
class SolidApps : public Card {
    Q_OBJECT

public:
    SolidApps(Settings *settings, OrigamiClient *client, QWidget *parent = nullptr);
    QStringList apps() const;
    PaperDropdown *open() const { return m_open; }
    QLineEdit *field() const { return m_field; }
    // The remove button beside an app, for tests.
    PaperButton *removeButton(const QString &app) const;
    void add(const QString &app);
    void remove(const QString &app);

private:
    void refresh();
    void refreshOpen();

    Settings *m_settings;
    OrigamiClient *m_client;
    QVBoxLayout *m_list;
    Ink *m_empty;
    PaperDropdown *m_open;
    QLineEdit *m_field;
    QList<QPair<QString, PaperButton *>> m_rows;
};
