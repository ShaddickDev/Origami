#pragma once

#include <memory>
#include <vector>

#include "tactile.h"

// The page list down the side: paper tabs. The chosen one is pulled out
// with an accent crease that slides from tab to tab; a hovered one leans out.
// Up and Down move through it.
class Rail : public Tactile {
    Q_OBJECT

public:
    struct Entry {
        QString id;
        QString label;
        bool soon = false;
        QString section;
    };

    explicit Rail(QWidget *parent = nullptr);
    void setEntries(const QList<Entry> &entries);
    int current() const { return m_current; }
    void setCurrent(int index);
    int count() const { return int(m_entries.size()); }
    QRectF entryRect(int index) const;
    QSize sizeHint() const override;

    // A small line drawing for each page.
    static void glyph(QPainter &p, const QString &id, const QRectF &box, const QColor &color);

signals:
    void currentChanged(int index);

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    int indexAt(QPointF pos) const;

    QList<Entry> m_entries;
    std::vector<std::unique_ptr<Spring>> m_lean;
    Spring m_crease{this, 380, 28};
    int m_current = 0, m_hovered = -1;
};
