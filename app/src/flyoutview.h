#pragma once

#include <QHash>
#include <QPixmap>
#include <QWidget>

#include "motion.h"
#include "origamiclient.h"

// The flyout picker: themes or downloaded wallpapers in a strip that slides
// to keep the chosen one in the middle. Left and Right look, Enter (or a
// click) puts it on, Tab switches between themes and wallpapers, Escape
// closes. Nothing changes until something is put on.
class FlyoutView : public QWidget {
    Q_OBJECT

public:
    enum Tab { Themes, Wallpapers };
    struct Item {
        QString id, name, picture;
        bool current = false;
    };

    explicit FlyoutView(OrigamiClient *client, QWidget *parent = nullptr);
    // Opens on a tab, with the one in use chosen.
    void open(Tab tab);
    Tab tab() const { return m_tab; }
    void setTab(Tab tab);
    QList<Item> items() const { return m_items; }
    int chosen() const { return m_chosen; }
    void choose(int index);
    // Puts the chosen one on, and closes.
    void use();
    QSize sizeHint() const override { return {880, 330}; }
    QRectF cardRect(int index) const;

signals:
    void finished();

protected:
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    void rebuild();
    QPixmap picture(const QString &path);

    OrigamiClient *m_client;
    Tab m_tab = Themes;
    QList<Item> m_items;
    int m_chosen = 0;
    Spring m_slide{this, 380, 30};
    QHash<QString, QPixmap> m_pictures;
};
