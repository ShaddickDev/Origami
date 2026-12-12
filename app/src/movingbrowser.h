#pragma once

#include <QWidget>

#include "origamiclient.h"

class ChipRow;
class Ink;
class PaperButton;
class QLineEdit;
class TileGrid;

// Moving wallpapers to find and pick: MotionBGs (read from its pages) or
// Pexels Videos (with the user's own free key). Omarchy plays the one picked.
class MovingBrowser : public QWidget {
    Q_OBJECT

public:
    explicit MovingBrowser(OrigamiClient *client, QWidget *parent = nullptr);
    TileGrid *results() const { return m_results; }
    QString provider() const { return m_provider; }

signals:
    void said(const QString &message, bool problem);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void search(int page = 1);
    void found(const QList<OrigamiClient::MovingClip> &clips, bool more);
    void refreshKey();

    OrigamiClient *m_client;
    QString m_provider = QStringLiteral("motionbgs");
    int m_page = 1;
    bool m_searched = false;
    ChipRow *m_providers;
    QLineEdit *m_field, *m_key;
    QWidget *m_keyRow;
    Ink *m_status;
    TileGrid *m_results;
    PaperButton *m_more;
};
