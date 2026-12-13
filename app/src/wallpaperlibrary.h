#pragma once
#include "origamiclient.h"
#include <QJsonObject>
#include <QWidget>

class ChipRow;
class Ink;
class PaperButton;
class QLineEdit;
class TileGrid;

class WallpaperLibrary : public QWidget {
    Q_OBJECT
public:
    explicit WallpaperLibrary(OrigamiClient *client, QWidget *parent = nullptr, const QString &config = {});
    TileGrid *grid() const { return m_grid; }
    static QString importPicture(const QString &source, const QString &folder);
signals:
    void said(const QString &message, bool problem);
protected:
    void showEvent(QShowEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
private:
    using Saved = OrigamiClient::SavedWallpaper;
    void refresh();
    void preview(const Saved &wall);
    void remove(const Saved &wall);
    void importFiles();
    void importPaths(const QStringList &files);
    bool save(const QJsonObject &data);
    QString label(const Saved &wall) const;
    OrigamiClient *m_client;
    QString m_path;
    QJsonObject m_meta;
    QLineEdit *m_filter;
    ChipRow *m_scope;
    TileGrid *m_grid;
    Ink *m_note;
    PaperButton *m_add, *m_theme;
};
