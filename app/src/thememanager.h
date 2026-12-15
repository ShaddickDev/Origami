#pragma once

#include "themecatalog.h"

class Settings;

class ThemeManager : public QWidget {
    Q_OBJECT

public:
    explicit ThemeManager(OrigamiClient *client, Settings *settings, QWidget *parent = nullptr);

signals:
    void edit(const QString &id);
    void said(const QString &message, bool problem);

private:
    void rebuild();
    void sync();
    void archive(const QString &id, bool remove);
    OrigamiClient *m_client;
    Settings *m_settings;
    QStringList hidden() const;
    QLineEdit *m_search;
    Ink *m_personal, *m_builtin, *m_empty;
    TileGrid *m_userGrid, *m_systemGrid;
    PaperButton *m_restore;
    bool m_busy = false;
};
