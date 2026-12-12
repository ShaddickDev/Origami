#include "prefixkeys.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QtMath>

#include "settings.h"
#include "style.h"

static const qreal kCap = 74, kGap = 14;

PrefixKeys::PrefixKeys(Settings *settings, const QList<Key> &keys, QWidget *parent)
    : Tactile(parent), m_settings(settings), m_keys(keys) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    for (int i = 0; i < keys.size(); ++i) {
        m_lift.append(std::make_shared<Spring>(this, 520, 22));
        m_shake.append(std::make_shared<Spring>(this, 900, 9));
        follow(m_lift.last().get());
        follow(m_shake.last().get());
    }
    connect(settings, &Settings::changed, this, [this](const QString &key) {
        for (const Key &k : m_keys)
            if (k.setting == key)
                update();
    });
}

QSize PrefixKeys::sizeHint() const { return QSize(int(m_keys.size() * (kCap + kGap) + 20), 128); }

QRectF PrefixKeys::capRect(int index) const {
    const qreal total = m_keys.size() * kCap + (m_keys.size() - 1) * kGap;
    // Narrow windows squeeze the gaps before the caps.
    const qreal gap = qMax<qreal>(4, qMin(kGap, (width() - 8 - m_keys.size() * kCap) / qMax(1, int(m_keys.size()) - 1)));
    const qreal width_ = qMin(total, m_keys.size() * kCap + (m_keys.size() - 1) * gap);
    qreal x = (width() - width_) / 2 + index * (kCap + gap);
    if (isRightToLeft())
        x = width() - x - kCap;
    return QRectF(x, 14, kCap, kCap);
}

int PrefixKeys::at(QPointF pos) const {
    for (int i = 0; i < m_keys.size(); ++i)
        if (capRect(i).adjusted(0, -10, 0, 30).contains(pos))
            return i;
    return -1;
}

void PrefixKeys::listen(int index) {
    if (m_listening >= 0)
        m_lift[m_listening]->setTarget(0);
    m_listening = index;
    if (index >= 0) {
        m_focus = index;
        m_lift[index]->setTarget(1);
        setFocus();
    }
    update();
}

void PrefixKeys::mouseMoveEvent(QMouseEvent *event) {
    const int hot = at(event->position());
    if (hot != m_hot) {
        m_hot = hot;
        setCursor(hot >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void PrefixKeys::mousePressEvent(QMouseEvent *event) {
    const int i = at(event->position());
    listen(i == m_listening ? -1 : i);
}

void PrefixKeys::focusOutEvent(QFocusEvent *event) {
    listen(-1);
    Tactile::focusOutEvent(event);
}

bool PrefixKeys::event(QEvent *e) {
    // While listening for a prefix symbol, claim every key before MainWindow's
    // QShortcuts (/, ?, Q, 1-0, Esc) can hijack it.
    if (e->type() == QEvent::ShortcutOverride && m_listening >= 0) {
        e->accept();
        return true;
    }
    return Tactile::event(e);
}

void PrefixKeys::keyPressEvent(QKeyEvent *event) {
    if (m_listening < 0) {
        switch (event->key()) {
        case Qt::Key_Left:
        case Qt::Key_Right: {
            const int step = (event->key() == Qt::Key_Right) != isRightToLeft() ? 1 : -1;
            m_focus = qBound(0, m_focus + step, int(m_keys.size()) - 1);
            update();
            return;
        }
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space:
            listen(m_focus);
            return;
        default:
            Tactile::keyPressEvent(event);
            return;
        }
    }
    if (event->key() == Qt::Key_Escape) {
        listen(-1);
        return;
    }
    const QString typed = event->text();
    if (typed.isEmpty() || event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
        return;
    const int i = m_listening;
    const QString key = m_keys[i].setting;
    if (typed == m_settings->text(key) || m_settings->set(key, typed)) {
        listen(-1);
        Burst::from(this, capRect(i).center());
    } else {
        // Not a prefix this can take: shake, and keep listening.
        m_shake[i]->snap(0);
        m_shake[i]->fling(0, 40);
    }
}

void PrefixKeys::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal rad = qMin<qreal>(qMax<qreal>(st.radius(), 6), 14);
    for (int i = 0; i < m_keys.size(); ++i) {
        const qreal lift = m_lift[i]->value();
        const bool listening = i == m_listening;
        const bool hot = i == m_hot || (hasFocus() && keyboardFocus() && i == m_focus);
        QRectF cap = capRect(i).translated(qSin(m_shake[i]->value() * 0.4) * m_shake[i]->value() * 0.5, -lift * 8);
        // The well it sits in, and its side, deeper when lifted.
        const QRectF well = capRect(i).adjusted(-3, 4, 3, 7);
        p.setPen(Qt::NoPen);
        p.setBrush(Style::mix(st.paper(), st.ink(), 0.08));
        p.drawRoundedRect(well, rad + 2, rad + 2);
        p.setBrush(Style::mix(st.paperHi(), st.ink(), 0.18 + 0.06 * lift));
        p.drawRoundedRect(cap.translated(0, 5 + lift * 4), rad, rad);
        p.setBrush(listening ? st.accent() : hot ? Style::mix(st.paperHi(), st.accent(), 0.1) : st.paperHi());
        p.setPen(QPen(listening ? st.accent() : hot ? st.inkSoft() : st.line(), 1));
        p.drawRoundedRect(cap, rad, rad);
        // A folded corner: paper.
        const qreal f = 10;
        p.setPen(Qt::NoPen);
        p.setBrush(Style::alpha(listening ? st.onAccent() : st.ink(), 0.12));
        const QPointF corner = isRightToLeft() ? cap.topLeft() : cap.topRight();
        const qreal dir = isRightToLeft() ? 1 : -1;
        p.drawPolygon(QPolygonF({corner + QPointF(dir * f, 0), corner + QPointF(0, f), corner + QPointF(dir * f, f)}));
        p.setPen(listening ? st.onAccent() : st.ink());
        p.setFont(st.font(listening ? 13 : 30, QFont::Bold));
        p.drawText(cap, Qt::AlignCenter, listening ? tr("type a\nsymbol") : QChar(0x2066) + m_settings->text(m_keys[i].setting) + QChar(0x2069));
        // What it searches, under it.
        p.setPen(listening ? st.ink() : st.inkSoft());
        p.setFont(st.font(12, QFont::DemiBold));
        p.drawText(QRectF(cap.center().x() - 60, capRect(i).bottom() + 12, 120, 20), Qt::AlignCenter, m_keys[i].label);
    }
}
