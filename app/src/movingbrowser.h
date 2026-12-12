#pragma once

#include <QWidget>

#include "origamiclient.h"

class ChipRow;
class Ink;
class PaperButton;
class QLineEdit;
class TileGrid;

// Backgrounds to find and pick beyond Wallhaven. Moving: MotionBGs (read from
// its pages) or Pexels Videos (with the user's own free key), which Omarchy
// plays. Still: Openverse's openly licensed pictures, or Pexels Photos.
class MovingBrowser : public QWidget {
    Q_OBJECT

public:
    enum Kind { Moving, Still };
    explicit MovingBrowser(OrigamiClient *client, Kind kind = Moving, QWidget *parent = nullptr);
    TileGrid *results() const { return m_results; }
    QString provider() const { return m_provider; }

signals:
    void said(const QString &message, bool problem);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void search(int page = 1);
    void found(const QString &provider, const QList<OrigamiClient::MovingClip> &clips, bool more);
    void refreshKey();
    bool needsPexels() const { return m_provider.startsWith(QLatin1String("pexels")); }

    OrigamiClient *m_client;
    Kind m_kind;
    QString m_provider;
    int m_page = 1;
    bool m_searched = false;
    ChipRow *m_providers;
    QLineEdit *m_field, *m_key;
    QWidget *m_keyRow;
    Ink *m_status;
    TileGrid *m_results;
    PaperButton *m_more;
};
