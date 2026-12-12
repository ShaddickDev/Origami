#pragma once

#include <memory>

#include "tactile.h"

class Settings;

// Spotlight's prefixes as keycaps, one per kind of search. Click one (or
// Tab to it and press Enter) and it lifts, waiting; type a symbol and it
// presses down with that symbol on it. One that can't be a prefix (a
// letter, a space, another key's symbol) makes it shake. Esc leaves it.
class PrefixKeys : public Tactile {
    Q_OBJECT

public:
    struct Key {
        QString setting, label;
    };
    PrefixKeys(Settings *settings, const QList<Key> &keys, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return {320, 120}; }
    QRectF capRect(int index) const;
    // Which key is waiting for a symbol, or -1.
    int listening() const { return m_listening; }
    void listen(int index);

protected:
    bool event(QEvent *e) override;
    void paintEvent(QPaintEvent *) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    int at(QPointF pos) const;

    Settings *m_settings;
    QList<Key> m_keys;
    int m_hot = -1, m_listening = -1, m_focus = 0;
    QList<std::shared_ptr<Spring>> m_lift, m_shake;
};
