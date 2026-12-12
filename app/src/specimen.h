#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "tactile.h"

// A choice made by picking a picture. Each card tilts toward the pointer in
// 3D; the chosen one lifts off the page and its corner folds down in the
// accent. Left and right (or a click) choose.
class SpecimenPicker : public Tactile {
    Q_OBJECT

public:
    // Draws a card's picture into `area`; `chosen` lets it use the accent.
    using Painter = std::function<void(QPainter &, const QRectF &area, bool chosen)>;
    struct Option {
        QString id;
        QString label;
        Painter paint;
    };

    explicit SpecimenPicker(QWidget *parent = nullptr);
    void setOptions(const QList<Option> &options);
    void setCurrent(const QString &id);
    QString current() const;
    QRectF cardRect(int index) const;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {240, 140}; }

signals:
    void picked(const QString &id);

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    struct Card {
        std::unique_ptr<Spring> lift, tiltX, tiltY, fold;
    };
    int indexAt(QPointF pos) const;
    void choose(int index);

    QList<Option> m_options;
    std::vector<Card> m_cards;
    int m_current = -1, m_pressed = -1;
};
