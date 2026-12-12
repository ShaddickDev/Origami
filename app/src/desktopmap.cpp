#include "desktopmap.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include "style.h"

static const qreal kChipH = 30, kChipGap = 6, kBelow = 14;

DesktopMap::DesktopMap(OrigamiClient *client, QWidget *parent) : Tactile(parent), m_client(client) {
    follow(&m_dragLift);
    setMouseTracking(true);
    // A picture of a real screen: its left is the screen's left in any language.
    setLayoutDirection(Qt::LeftToRight);
    setMinimumSize(360, 220);
    setFocusPolicy(Qt::NoFocus);
    connect(client, &OrigamiClient::stateChanged, this, [this] { relayout(isVisible()); });
    connect(client, &OrigamiClient::statusChanged, this, qOverload<>(&QWidget::update));
    relayout(false);
}

void DesktopMap::resizeEvent(QResizeEvent *event) {
    Tactile::resizeEvent(event);
    relayout(false);
}

QRectF DesktopMap::target(const OrigamiClient::Window &w) const {
    const QRectF m = m_monitors.value(w.monitor);
    for (const OrigamiClient::Monitor &mon : m_client->state().monitors) {
        if (mon.name != w.monitor || mon.geometry.width() <= 0)
            continue;
        const qreal k = m.width() / mon.geometry.width();
        const QRectF r((w.geometry.x() - mon.geometry.x()) * k + m.left(), (w.geometry.y() - mon.geometry.y()) * k + m.top(),
                       w.geometry.width() * k, w.geometry.height() * k);
        return r.intersected(m.adjusted(2, 2, -2, -2));
    }
    return {};
}

void DesktopMap::relayout(bool animate) {
    const OrigamiClient::State &s = m_client->state();
    m_monitors.clear();
    m_chips.clear();
    if (s.monitors.isEmpty()) {
        m_windows.clear();
        update();
        return;
    }
    // Fit the monitors' layout into the space left above the workspace rows.
    QRect box;
    for (const auto &m : s.monitors)
        box = box.united(m.geometry);
    const QRectF area = QRectF(rect()).adjusted(16, 28, -16, -(kChipH + kBelow + 12));
    const qreal k = qMin(area.width() / qMax(1, box.width()), area.height() / qMax(1, box.height()));
    const QPointF origin(area.center().x() - box.width() * k / 2, area.center().y() - box.height() * k / 2);
    for (const auto &m : s.monitors) {
        const QRectF r(origin.x() + (m.geometry.x() - box.x()) * k, origin.y() + (m.geometry.y() - box.y()) * k,
                       m.geometry.width() * k, m.geometry.height() * k);
        m_monitors.insert(m.name, r.adjusted(4, 4, -4, -4));
    }
    // A row of workspace chips under each monitor.
    for (const auto &m : s.monitors) {
        const QRectF mr = m_monitors.value(m.name);
        QList<const OrigamiClient::Workspace *> mine;
        for (const auto &w : s.workspaces)
            if (w.monitor == m.name && !w.special)
                mine.append(&w);
        const qreal chipW = qMin<qreal>(44, (mr.width() - (mine.size() - 1) * kChipGap) / qMax(1, int(mine.size())));
        const qreal total = mine.size() * chipW + (mine.size() - 1) * kChipGap;
        qreal x = mr.center().x() - total / 2;
        const qreal y = mr.bottom() + kBelow;
        for (const auto *w : mine) {
            m_chips.insert(w->id, QRectF(x, y, chipW, kChipH));
            x += chipW + kChipGap;
        }
    }
    // Windows on each monitor's shown workspace glide to where they are now.
    QHash<QString, QString> shown;
    for (const auto &m : s.monitors)
        shown.insert(m.name, m.workspace);
    QSet<QString> keep;
    m_order.clear();
    for (const auto &w : s.windows) {
        if (shown.value(w.monitor) != w.workspace || w.workspace.isEmpty())
            continue;
        keep.insert(w.id);
        // Floating windows draw last, above the tiled ones.
        if (w.floating)
            m_order.append(w.id);
        else
            m_order.prepend(w.id);
        const QRectF t = target(w);
        auto it = m_windows.find(w.id);
        if (it == m_windows.end()) {
            auto a = std::make_shared<Anim>();
            a->x = std::make_unique<Spring>(this, 300, 24);
            a->y = std::make_unique<Spring>(this, 300, 24);
            a->w = std::make_unique<Spring>(this, 300, 24);
            a->h = std::make_unique<Spring>(this, 300, 24);
            a->fade = std::make_unique<Spring>(this, 200, 22);
            for (Spring *sp : {a->x.get(), a->y.get(), a->w.get(), a->h.get(), a->fade.get()})
                follow(sp);
            // New windows unfold from their middle.
            a->x->snap(t.center().x());
            a->y->snap(t.center().y());
            a->w->snap(0);
            a->h->snap(0);
            a->fade->snap(0);
            it = m_windows.insert(w.id, a);
            if (!animate) {
                a->x->snap(t.x());
                a->y->snap(t.y());
                a->w->snap(t.width());
                a->h->snap(t.height());
                a->fade->snap(1);
                continue;
            }
        }
        Anim &a = *it.value();
        a.x->setTarget(t.x());
        a.y->setTarget(t.y());
        a.w->setTarget(t.width());
        a.h->setTarget(t.height());
        a.fade->setTarget(1);
        if (!animate) {
            for (Spring *sp : {a.x.get(), a.y.get(), a.w.get(), a.h.get(), a.fade.get()})
                sp->snap(sp->target());
        }
    }
    for (auto it = m_windows.begin(); it != m_windows.end();)
        it = keep.contains(it.key()) ? std::next(it) : m_windows.erase(it);
    update();
}

QRectF DesktopMap::monitorRect(const QString &name) const { return m_monitors.value(name); }
QRectF DesktopMap::chipRect(const QString &workspace) const { return m_chips.value(workspace); }

QRectF DesktopMap::windowRect(const QString &id) const {
    const auto a = m_windows.value(id);
    if (!a)
        return {};
    return QRectF(a->x->value(), a->y->value(), a->w->value(), a->h->value());
}

DesktopMap::Hit DesktopMap::hitAt(QPointF pos) const {
    for (auto it = m_chips.begin(); it != m_chips.end(); ++it)
        if (it.value().adjusted(-2, -2, 2, 2).contains(pos))
            return {Hit::Chip, it.key()};
    for (int i = m_order.size() - 1; i >= 0; --i)
        if (windowRect(m_order[i]).contains(pos))
            return {Hit::Window, m_order[i]};
    return {};
}

void DesktopMap::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const OrigamiClient::State &s = m_client->state();

    if (m_client->status() != OrigamiClient::Status::Ready || s.monitors.isEmpty()) {
        p.setPen(st.inkSoft());
        p.setFont(st.font(15, QFont::DemiBold));
        const QString title = m_client->status() == OrigamiClient::Status::Connecting ? tr("Looking for origamid…")
                                                                                       : tr("Your desktop will show up here");
        p.drawText(QRectF(rect()).adjusted(20, 0, -20, -height() / 2 + 8), Qt::AlignHCenter | Qt::AlignBottom, title);
        p.setPen(st.inkFaint());
        p.setFont(st.font(13));
        p.drawText(QRectF(rect()).adjusted(20, height() / 2 + 6, -20, 0), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                   m_client->problem().isEmpty() ? tr("Origami reads it from origamid.") : m_client->problem());
        return;
    }

    const qreal rad = qMax<qreal>(3, st.radius() * 0.5);
    for (const auto &m : s.monitors) {
        const QRectF r = m_monitors.value(m.name);
        st.shadow(p, r, rad, m.focused ? 0.45 : 0.2);
        QLinearGradient wall(r.topLeft(), r.bottomRight());
        wall.setColorAt(0, Style::mix(st.ground(), st.spectrum(4), m.focused ? 0.3 : 0.18));
        wall.setColorAt(1, Style::mix(st.ground(), st.spectrum(5), m.focused ? 0.28 : 0.15));
        p.setPen(QPen(m.focused ? Style::alpha(st.accent(), 0.8) : st.line(), m.focused ? 1.5 : 1));
        p.setBrush(wall);
        p.drawRoundedRect(r, rad, rad);
        p.setPen(m.focused ? st.inkSoft() : st.inkFaint());
        p.setFont(st.font(11, QFont::DemiBold));
        p.drawText(QRectF(r.left(), r.top() - 18, r.width(), 16), Qt::AlignLeft | Qt::AlignVCenter, m.name);
    }

    // Windows.
    for (const QString &id : m_order) {
        const OrigamiClient::Window *w = nullptr;
        for (const auto &x : s.windows)
            if (x.id == id)
                w = &x;
        if (!w)
            continue;
        QRectF r = windowRect(id);
        if (r.width() < 2 || r.height() < 2)
            continue;
        const bool held = m_dragging && m_pressed.kind == Hit::Window && m_pressed.id == id;
        const bool hot = m_hover.kind == Hit::Window && m_hover.id == id;
        p.save();
        p.setOpacity(windowRect(id).isEmpty() ? 0 : m_windows.value(id)->fade->value() * (held ? 0.35 : 1));
        p.setPen(QPen(w->focused ? st.accent() : hot ? Style::alpha(st.ink(), 0.5) : st.line(), w->focused ? 1.6 : 1));
        p.setBrush(hot ? Style::mix(st.paperHi(), st.ink(), 0.06) : Style::mix(st.ground(), st.paperHi(), 0.7));
        p.drawRoundedRect(r, 2, 2);
        p.setPen(Qt::NoPen);
        p.setBrush(st.line());
        for (int l = 0; l < 4 && r.height() > 60 && r.top() + 34 + l * 10 < r.bottom() - 6; ++l)
            p.drawRoundedRect(QRectF(r.left() + 8, r.top() + 32 + l * 10, (r.width() - 16) * (l % 2 ? 0.55 : 0.8), 3), 1.5, 1.5);
        // An initial, and the app's name when there's room.
        const QString label = w->appId.isEmpty() ? w->title : w->appId;
        const qreal disc = qMin<qreal>(18, qMin(r.width(), r.height()) * 0.5);
        if (disc >= 8) {
            const QPointF c = r.topLeft() + QPointF(disc / 2 + 5, disc / 2 + 5);
            p.setPen(Qt::NoPen);
            p.setBrush(Style::alpha(st.spectrum(int(qHash(label) % 6)), 0.9));
            p.drawEllipse(c, disc / 2, disc / 2);
            p.setPen(st.ground());
            p.setFont(st.font(disc * 0.6, QFont::Bold));
            p.drawText(QRectF(c.x() - disc / 2, c.y() - disc / 2, disc, disc), Qt::AlignCenter, label.left(1).toUpper());
            if (r.width() > disc + 40) {
                p.setPen(st.inkSoft());
                p.setFont(st.font(11));
                const QFontMetricsF fm(p.font());
                p.drawText(QRectF(r.left() + disc + 10, r.top() + 5, r.width() - disc - 14, disc), Qt::AlignVCenter,
                           fm.elidedText(label, Qt::ElideRight, r.width() - disc - 14));
            }
        }
        p.restore();
    }

    // Workspace chips.
    for (const auto &w : s.workspaces) {
        if (!m_chips.contains(w.id))
            continue;
        const QRectF r = m_chips.value(w.id);
        const bool target = m_dragging && m_hover.kind == Hit::Chip && m_hover.id == w.id;
        const bool hot = (m_hover.kind == Hit::Chip && m_hover.id == w.id) || target;
        const QRectF c = r.translated(0, hot ? -2 : 0);
        st.shadow(p, c, 4, hot ? 0.5 : 0.1);
        p.setPen(w.active ? Qt::NoPen : QPen(target ? st.accent() : st.line(), target ? 2 : 1));
        p.setBrush(w.active ? st.accent() : hot ? st.paperHi() : st.paper());
        p.drawRoundedRect(c, 4, 4);
        p.setPen(w.active ? st.onAccent() : st.ink());
        p.setFont(st.font(12, QFont::DemiBold));
        p.drawText(c.adjusted(0, 0, 0, -6), Qt::AlignCenter, w.name);
        // One dot per window, up to five.
        p.setPen(Qt::NoPen);
        p.setBrush(w.active ? Style::alpha(st.onAccent(), 0.7) : st.inkFaint());
        const int dots = qMin(w.windows, 5);
        for (int i = 0; i < dots; ++i)
            p.drawEllipse(QPointF(c.center().x() + (i - (dots - 1) / 2.0) * 5, c.bottom() - 6), 1.5, 1.5);
    }

    // The window being carried, under the pointer.
    if (m_dragging && m_pressed.kind == Hit::Window) {
        const QRectF from = windowRect(m_pressed.id);
        const qreal shrink = 1 - 0.35 * m_dragLift.value();
        QRectF g(0, 0, from.width() * shrink, from.height() * shrink);
        g.moveCenter(m_pointer);
        st.shadow(p, g, 2, 0.4 + 0.6 * m_dragLift.value());
        p.setPen(QPen(st.accent(), 1.5));
        p.setBrush(Style::alpha(st.paperHi(), 0.95));
        p.drawRoundedRect(g, 2, 2);
    }
}

void DesktopMap::mousePressEvent(QMouseEvent *event) {
    m_pressed = hitAt(event->position());
    m_pressPos = m_pointer = event->position();
    m_dragging = false;
    if (m_pressed.kind != Hit::Nothing)
        m_press.setTarget(1);
}

void DesktopMap::mouseMoveEvent(QMouseEvent *event) {
    m_pointer = event->position();
    const Hit hit = hitAt(m_pointer);
    if (hit.kind != m_hover.kind || hit.id != m_hover.id) {
        m_hover = hit;
        update();
    }
    if ((event->buttons() & Qt::LeftButton) && m_pressed.kind == Hit::Window && !m_dragging
        && (m_pointer - m_pressPos).manhattanLength() > 6) {
        m_dragging = true;
        m_dragLift.setTarget(1);
    }
    if (m_dragging)
        update();
    setCursor(m_dragging ? Qt::ClosedHandCursor : hit.kind != Hit::Nothing ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void DesktopMap::mouseReleaseEvent(QMouseEvent *event) {
    m_press.setTarget(0);
    const Hit hit = hitAt(event->position());
    if (m_dragging) {
        m_dragging = false;
        m_dragLift.snap(0);
        if (hit.kind == Hit::Chip) {
            m_client->moveWindow(m_pressed.id, hit.id);
            Burst::from(this, m_chips.value(hit.id).center());
        }
    } else if (hit.kind == m_pressed.kind && hit.id == m_pressed.id) {
        if (hit.kind == Hit::Window)
            m_client->focusWindow(hit.id);
        else if (hit.kind == Hit::Chip)
            m_client->focusWorkspace(hit.id);
    }
    m_pressed = {};
    update();
}

void DesktopMap::leaveEvent(QEvent *event) {
    Tactile::leaveEvent(event);
    m_hover = {};
    update();
}
