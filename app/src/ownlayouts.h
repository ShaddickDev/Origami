#pragma once

#include <QList>
#include <QRectF>

#include "chrome.h"

class Ink;
class OrigamiClient;
class PaperButton;
class PaperDropdown;
class QLineEdit;
class QVBoxLayout;

// Snap layouts of the user's own, offered by the snap picker beside the
// built-in ones: each made of columns (in percent of the display's width),
// with the last column split into rows, for every display or one of them.
// Kept in ~/.config/origami/layouts.json, which origamid reads.
class OwnLayouts : public Card {
    Q_OBJECT

public:
    struct Layout {
        QString name, display;
        QList<QRectF> zones;
    };

    explicit OwnLayouts(OrigamiClient *client, QWidget *parent = nullptr);

    // Zones for columns given as percentages ("60 40"), the last one split
    // into `rows`. Empty when the columns don't make a layout.
    static QList<QRectF> zones(const QString &columns, int rows);
    static QString file();
    static QList<Layout> load();

    QList<Layout> layouts() const { return m_layouts; }
    QLineEdit *nameField() const { return m_name; }
    QLineEdit *columnsField() const { return m_columns; }
    PaperDropdown *rows() const { return m_rows; }
    PaperDropdown *display() const { return m_display; }
    PaperButton *addButton() const { return m_add; }
    PaperButton *removeButton(const QString &name) const;
    // Adds the layout the fields describe. False, with the reason said, when
    // they don't make one.
    bool add();
    void remove(const QString &name);

signals:
    void said(const QString &message, bool problem);

private:
    void save();
    void refresh();
    void refreshDisplays();
    void refreshPreview();

    OrigamiClient *m_client;
    QList<Layout> m_layouts;
    QVBoxLayout *m_list;
    Ink *m_empty;
    QLineEdit *m_name, *m_columns;
    PaperDropdown *m_rows, *m_display;
    PaperButton *m_add;
    QWidget *m_preview;
    QList<QPair<QString, PaperButton *>> m_rowButtons;
};
