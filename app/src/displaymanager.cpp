#include "displaymanager.h"

#include <QFontMetricsF>
#include <algorithm>
#include <cmath>

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMap>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtMath>

#include "chrome.h"
#include "prismmark.h"
#include "style.h"

using Screen = OrigamiClient::Display;

static QRect layoutRect(const Screen &d) { return QRect(QPoint(d.x, d.y), d.logical()); }

// Numbers and units kept left to right inside right-to-left text, so
// "144 Hz" and "2560 × 1440" don't come out reversed.
static QString ltr(const QString &text) { return QChar(0x2066) + text + QChar(0x2069); }

static QString hz(double rate) { return ltr(QStringLiteral("%1 Hz").arg(qRound(rate))); }

static QString pixels(int w, int h) { return ltr(QStringLiteral("%1 × %2").arg(w).arg(h)); }

static QString scaleId(double s) {
    QString t = QString::number(s, 'f', 6);
    while (t.endsWith('0'))
        t.chop(1);
    if (t.endsWith('.'))
        t.chop(1);
    return t;
}

// ---------------------------------------------------------- DisplayArranger

DisplayArranger::DisplayArranger(OrigamiClient *client, QWidget *parent) : Tactile(parent), m_client(client) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    connect(client, &OrigamiClient::displaysChanged, this, [this] {
        if (!m_dragging.isEmpty()) {
            const auto &next = m_client->displays();
            if (next.size() == m_live.size() && std::equal(next.begin(), next.end(), m_live.cbegin(),
                    [](const Screen &a, const Screen &b) { return a.name == b.name && layoutRect(a) == layoutRect(b); }))
                return;
            finishDrag(false);
        }
        m_live = m_client->displays();
        bool still = false;
        for (const Screen &d : m_live)
            still |= d.name == m_selected;
        if (!still && !m_live.isEmpty()) {
            QString pick = m_live.first().name;
            for (const Screen &d : m_live)
                if (d.focused)
                    pick = d.name;
            select(pick);
        }
        update();
    });
    m_live = client->displays();
    for (const Screen &d : m_live)
        if (d.focused || m_selected.isEmpty())
            m_selected = d.name;
}

void DisplayArranger::select(const QString &name) {
    if (name == m_selected)
        return;
    m_selected = name;
    update();
    emit selectedChanged(name);
}

QTransform DisplayArranger::view() const {
    QRect box;
    for (const Screen &d : m_live)
        box = box.united(layoutRect(d));
    if (box.isEmpty())
        return {};
    const qreal pad = 20;
    const qreal k = qMin((width() - 2 * pad) / box.width(), (height() - 2 * pad) / box.height());
    QTransform t;
    t.translate((width() - box.width() * k) / 2, (height() - box.height() * k) / 2);
    t.scale(k, k);
    t.translate(-box.left(), -box.top());
    return t;
}

QRectF DisplayArranger::tileRect(const QString &name) const {
    for (const Screen &d : m_live)
        if (d.name == name)
            return view().mapRect(QRectF(layoutRect(d))).adjusted(2, 2, -2, -2)
                .translated(name == m_dragging ? m_offset : QPointF());
    return {};
}

QString DisplayArranger::at(QPointF pos) const {
    for (const Screen &d : m_live)
        if (tileRect(d.name).contains(pos))
            return d.name;
    return {};
}

QPoint DisplayArranger::snap(const QList<OrigamiClient::Display> &all, const QString &name, QPoint at) {
    QSize size;
    QList<QRect> others;
    for (const Screen &d : all) {
        if (d.name == name)
            size = d.logical();
        else
            others << layoutRect(d);
    }
    if (others.isEmpty())
        return {0, 0};
    const int w = size.width(), h = size.height();
    // Edges line up when they come close.
    const auto align = [](int v, const QList<int> &marks, int reach) {
        int nearest = v;
        for (int m : marks) {
            const int distance = qAbs(v - m);
            if (distance <= reach) {
                nearest = m;
                reach = distance;
            }
        }
        return nearest;
    };
    QPoint best;
    qint64 bestDist = -1;
    for (const QRect &o : others) {
        const int reachX = qMax(16, w / 12), reachY = qMax(16, h / 12);
        const QList<int> ys = {o.top(), o.bottom() + 1 - h, o.top() + (o.height() - h) / 2};
        const QList<int> xs = {o.left(), o.right() + 1 - w, o.left() + (o.width() - w) / 2};
        // Touching each side of this display, slid along it as near as can be.
        const QList<QPoint> spots = {
            {o.right() + 1, align(qBound(o.top() - h + 1, at.y(), o.bottom()), ys, reachY)},
            {o.left() - w, align(qBound(o.top() - h + 1, at.y(), o.bottom()), ys, reachY)},
            {align(qBound(o.left() - w + 1, at.x(), o.right()), xs, reachX), o.bottom() + 1},
            {align(qBound(o.left() - w + 1, at.x(), o.right()), xs, reachX), o.top() - h},
        };
        for (const QPoint &p : spots) {
            const QRect r(p, size);
            if (std::any_of(others.begin(), others.end(), [&](const QRect &x) { return x.intersects(r); }))
                continue;
            const qint64 dist = qint64(p.x() - at.x()) * (p.x() - at.x()) + qint64(p.y() - at.y()) * (p.y() - at.y());
            if (bestDist < 0 || dist < bestDist) {
                bestDist = dist;
                best = p;
            }
        }
    }
    return bestDist < 0 ? at : best;
}

QString DisplayArranger::layout(const QList<OrigamiClient::Display> &all) {
    if (all.isEmpty())
        return {};
    int minX = all.first().x, minY = all.first().y;
    for (const Screen &d : all) {
        minX = qMin(minX, d.x);
        minY = qMin(minY, d.y);
    }
    QStringList places;
    for (const Screen &d : all)
        places << QStringLiteral("%1=%2x%3").arg(d.name).arg(d.x - minX).arg(d.y - minY);
    return places.join(' ');
}

void DisplayArranger::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton || !m_dragging.isEmpty())
        return;
    const QString name = at(event->position());
    if (name.isEmpty())
        return;
    select(name);
    if (m_live.size() < 2)
        return;
    m_dragging = name;
    m_grab = event->position();
    setCursor(Qt::ClosedHandCursor);
}

void DisplayArranger::mouseMoveEvent(QMouseEvent *event) {
    if (m_dragging.isEmpty()) {
        setCursor(at(event->position()).isEmpty() ? Qt::ArrowCursor : Qt::OpenHandCursor);
        return;
    }
    updateDrag(event->position());
}

void DisplayArranger::updateDrag(QPointF pos) {
    // Keep the fitted layout fixed until release. Only the preview snaps.
    const QPointF delta = pos - m_grab;
    if (m_target.isEmpty() && delta.manhattanLength() < 4)
        return;
    m_offset = delta;
    const qreal scale = view().m11();
    for (const Screen &d : std::as_const(m_live)) {
        if (d.name == m_dragging) {
            const QPoint want = QPoint(d.x, d.y) + (delta / scale).toPoint();
            m_target = QRect(snap(m_live, m_dragging, want), d.logical());
            break;
        }
    }
    update();
}

void DisplayArranger::mouseReleaseEvent(QMouseEvent *event) {
    if (m_dragging.isEmpty() || event->button() != Qt::LeftButton)
        return;
    updateDrag(event->position());
    finishDrag(true);
}

void DisplayArranger::finishDrag(bool commit) {
    const QString name = m_dragging;
    const QRect target = m_target;
    m_dragging.clear();
    m_offset = {};
    m_target = {};
    unsetCursor();
    update();
    if (!commit || target.isEmpty())
        return;
    const QString before = layout(m_live);
    for (Screen &d : m_live) {
        if (d.name == name) {
            d.x = target.x();
            d.y = target.y();
            break;
        }
    }
    const QString now = layout(m_live);
    if (now != before) {
        Burst::from(this, tileRect(name).center());
        emit arranged(now);
    }
}

void DisplayArranger::keyPressEvent(QKeyEvent *event) {
    if (!m_dragging.isEmpty()) {
        if (event->key() == Qt::Key_Escape)
            finishDrag(false);
        return;
    }
    if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right || event->key() == Qt::Key_Up
        || event->key() == Qt::Key_Down) {
        // Arrows move between displays in reading order.
        int i = 0;
        for (int k = 0; k < m_live.size(); ++k)
            if (m_live[k].name == m_selected)
                i = k;
        const int step = event->key() == Qt::Key_Right || event->key() == Qt::Key_Down ? 1 : -1;
        if (!m_live.isEmpty())
            select(m_live[(i + step + m_live.size()) % m_live.size()].name);
        return;
    }
    Tactile::keyPressEvent(event);
}

void DisplayArranger::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_live.isEmpty()) {
        p.setPen(st.inkFaint());
        p.setFont(st.font(13));
        p.drawText(rect(), Qt::AlignCenter, tr("No displays found"));
        return;
    }
    const qreal rad = qMin<qreal>(qMax<qreal>(st.radius(), 4), 10);
    QList<QPointF> dots;
    const QPointF shift = m_offset * -0.22;
    for (qreal y = std::fmod(shift.y(), 18.0) - 9; y < height(); y += 18)
        for (qreal x = std::fmod(shift.x(), 18.0) - 9; x < width(); x += 18)
            dots.append(QPointF(x, y));
    p.setPen(QPen(st.line(), 2, Qt::SolidLine, Qt::RoundCap));
    p.drawPoints(dots.constData(), dots.size());

    auto tiles = m_live;
    if (!m_target.isEmpty()) {
        for (int i = 0; i < tiles.size(); ++i) {
            if (tiles.at(i).name == m_dragging) {
                tiles.move(i, tiles.size() - 1);
                break;
            }
        }
        p.setPen(QPen(st.accent(), 2, Qt::DashLine));
        p.drawRoundedRect(view().mapRect(QRectF(m_target)).adjusted(2, 2, -2, -2), rad, rad);
    }
    for (const Screen &d : std::as_const(tiles)) {
        const QRectF r = tileRect(d.name);
        const bool on = d.name == m_selected;
        const bool held = d.name == m_dragging;
        st.shadow(p, r, rad, held ? 1.0 : on ? 0.6 : 0.3);
        p.setPen(QPen(on ? st.accent() : st.line(), on ? 2 : 1));
        p.setBrush(on ? Style::mix(st.paperHi(), st.accent(), 0.1) : st.paperHi());
        p.drawRoundedRect(r, rad, rad);
        if (on && hasFocus() && keyboardFocus())
            st.focusRing(p, r, rad);
        const QRectF text = r.adjusted(12, 10, -12, -10);
        p.setPen(st.ink());
        p.setFont(st.font(14, QFont::Bold));
        const QFontMetricsF big(p.font());
        p.drawText(text, Qt::AlignLeft | Qt::AlignTop, big.elidedText(ltr(d.name), Qt::ElideRight, text.width()));
        p.setPen(st.inkSoft());
        p.setFont(st.font(11));
        const QFontMetricsF small(p.font());
        const QString model = QStringList({d.make, d.model}).join(' ').trimmed();
        if (text.height() > 44)
            p.drawText(text.adjusted(0, 22, 0, 0), Qt::AlignLeft | Qt::AlignTop, small.elidedText(model, Qt::ElideRight, text.width()));
        p.setPen(on ? st.accent() : st.inkFaint());
        p.setFont(st.font(11, QFont::DemiBold));
        p.drawText(text, Qt::AlignLeft | Qt::AlignBottom,
                   small.elidedText(pixels(d.width, d.height) + QStringLiteral(" · ") + hz(d.refresh), Qt::ElideRight, text.width()));
    }
}

// ------------------------------------------------------------- PaperDropdown

// The list a PaperDropdown drops: its own compact scrollable window, closed by
// a click outside, Esc or a choice. Never over-expands past kMaxRows.
class DropList : public QWidget {
public:
    DropList(PaperDropdown *owner) : QWidget(owner, Qt::Popup), m_owner(owner) {
        setMouseTracking(true);
        setAttribute(Qt::WA_TranslucentBackground);
        setFocusPolicy(Qt::StrongFocus);
    }
    static constexpr int kRow = 34;
    static constexpr int kPad = 4;
    static constexpr int kMaxRows = 7;
    int hot = 0;
    int scroll = 0;

    int contentHeight() const { return int(m_owner->m_items.size()) * kRow; }
    int viewHeight() const { return qMax(kRow, height() - kPad * 2); }
    int maxScroll() const { return qMax(0, contentHeight() - viewHeight()); }

    void clampScroll() { scroll = qBound(0, scroll, maxScroll()); }
    void ensureVisible(int i) {
        const int top = i * kRow;
        const int bot = top + kRow;
        if (top < scroll)
            scroll = top;
        else if (bot > scroll + viewHeight())
            scroll = bot - viewHeight();
        clampScroll();
    }
    int indexAt(qreal y) const {
        if (y < kPad || y > height() - kPad)
            return -1;
        return int((y - kPad + scroll) / kRow);
    }
    QRectF rowRect(int i) const {
        const qreal rightPad = maxScroll() > 0 ? 12.0 : 4.0;
        return QRectF(4, kPad + i * kRow - scroll, width() - 4 - rightPad, kRow);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        const Style &st = Style::get();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal rad = qMin<qreal>(qMax<qreal>(st.radius(), 4), 10);
        p.setPen(QPen(st.line(), 1));
        p.setBrush(st.paperHi());
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);

        p.save();
        p.setClipRect(QRectF(2, kPad, width() - 4, viewHeight()));
        const auto &items = m_owner->m_items;
        const int first = qMax(0, scroll / kRow);
        const int last = qMin(int(items.size()) - 1, (scroll + viewHeight()) / kRow);
        for (int i = first; i <= last; ++i) {
            const QRectF r = rowRect(i);
            const bool cur = items[i].id == m_owner->m_current;
            if (i == hot) {
                p.setPen(Qt::NoPen);
                p.setBrush(Style::mix(st.paperHi(), st.accent(), 0.14));
                p.drawRoundedRect(r, 4, 4);
            }
            p.setPen(cur ? st.accent() : st.ink());
            p.setFont(st.font(13, cur ? QFont::Bold : QFont::Normal));
            p.drawText(r.adjusted(12, 0, -12, 0), Qt::AlignLeft | Qt::AlignVCenter, items[i].label);
            if (!items[i].detail.isEmpty()) {
                p.setPen(cur ? st.accent() : st.inkSoft());
                p.setFont(st.font(12));
                p.drawText(r.adjusted(12, 0, -12, 0), Qt::AlignRight | Qt::AlignVCenter, items[i].detail);
            }
        }
        p.restore();

        // Subtle scrollbar thumb when the list scrolls.
        if (maxScroll() > 0) {
            const qreal trackH = viewHeight() - 4;
            const qreal thumbH = qMax<qreal>(22, trackH * viewHeight() / contentHeight());
            const qreal thumbY = kPad + 2 + (trackH - thumbH) * scroll / maxScroll();
            p.setPen(Qt::NoPen);
            p.setBrush(Style::alpha(st.ink(), 0.28));
            p.drawRoundedRect(QRectF(width() - 8, thumbY, 4, thumbH), 2, 2);
        }
    }
    void wheelEvent(QWheelEvent *e) override {
        if (maxScroll() <= 0)
            return;
        const int delta = e->pixelDelta().y() != 0 ? -e->pixelDelta().y() : -(e->angleDelta().y() / 120) * kRow;
        if (delta == 0)
            return;
        scroll += delta;
        clampScroll();
        const int i = indexAt(e->position().y());
        if (i >= 0 && i < m_owner->m_items.size())
            hot = i;
        update();
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        const int i = indexAt(e->position().y());
        if (i != hot && i >= 0 && i < m_owner->m_items.size()) {
            hot = i;
            update();
        }
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (!rect().contains(e->position().toPoint())) {
            close();
            return;
        }
        const int i = indexAt(e->position().y());
        if (i >= 0 && i < m_owner->m_items.size())
            m_owner->choose(m_owner->m_items[i].id);
        close();
    }
    void keyPressEvent(QKeyEvent *e) override {
        const int n = int(m_owner->m_items.size());
        switch (e->key()) {
        case Qt::Key_Down:
            hot = qMin(hot + 1, n - 1);
            ensureVisible(hot);
            update();
            return;
        case Qt::Key_Up:
            hot = qMax(hot - 1, 0);
            ensureVisible(hot);
            update();
            return;
        case Qt::Key_PageDown:
            hot = qMin(hot + kMaxRows, n - 1);
            ensureVisible(hot);
            update();
            return;
        case Qt::Key_PageUp:
            hot = qMax(hot - kMaxRows, 0);
            ensureVisible(hot);
            update();
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space:
            if (hot >= 0 && hot < n)
                m_owner->choose(m_owner->m_items[hot].id);
            close();
            return;
        case Qt::Key_Escape:
            close();
            return;
        default:
            QWidget::keyPressEvent(e);
        }
    }

private:
    PaperDropdown *m_owner;
};

PaperDropdown::PaperDropdown(QWidget *parent) : Tactile(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
}

void PaperDropdown::setItems(const QList<Item> &items) {
    m_items = items;
    update();
}

void PaperDropdown::setCurrent(const QString &id) {
    m_current = id;
    update();
}

bool PaperDropdown::isOpen() const { return m_popup && m_popup->isVisible(); }

void PaperDropdown::open() {
    if (m_items.isEmpty())
        return;
    if (!m_popup)
        m_popup = new DropList(this);
    auto *list = static_cast<DropList *>(m_popup);
    list->hot = 0;
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items[i].id == m_current)
            list->hot = i;
    const int visibleRows = qMin(int(m_items.size()), DropList::kMaxRows);
    int h = visibleRows * DropList::kRow + DropList::kPad * 2;
    QPoint at = mapToGlobal(QPoint(0, height() + 4));
    if (const QScreen *s = screen()) {
        const QRect avail = s->availableGeometry().adjusted(8, 8, -8, -8);
        h = qMin(h, avail.height());
        if (at.y() + h > avail.bottom()) {
            const int aboveY = mapToGlobal(QPoint(0, 0)).y() - h - 4;
            at.setY(aboveY >= avail.top() ? aboveY : qMax(avail.top(), avail.bottom() - h));
        }
        at.setX(qBound(avail.left(), at.x(), qMax(avail.left(), avail.right() - width())));
    }
    m_popup->setGeometry(QRect(at, QSize(width(), h)));
    list->scroll = 0;
    list->ensureVisible(list->hot);
    m_popup->show();
    m_popup->setFocus();
}

void PaperDropdown::choose(const QString &id) {
    if (id == m_current)
        return;
    m_current = id;
    update();
    emit picked(id);
}

void PaperDropdown::mouseReleaseEvent(QMouseEvent *) { open(); }

void PaperDropdown::keyPressEvent(QKeyEvent *event) {
    int i = -1;
    for (int k = 0; k < m_items.size(); ++k)
        if (m_items[k].id == m_current)
            i = k;
    switch (event->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        open();
        return;
    case Qt::Key_Down:
        if (event->modifiers() & Qt::AltModifier)
            open();
        else if (i + 1 < m_items.size())
            choose(m_items[i + 1].id);
        return;
    case Qt::Key_Up:
        if (i > 0)
            choose(m_items[i - 1].id);
        return;
    default:
        Tactile::keyPressEvent(event);
    }
}

void PaperDropdown::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal rad = qMin<qreal>(qMax<qreal>(st.radius(), 4), 10);
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    p.setPen(QPen(m_hover.value() > 0.5 ? st.inkSoft() : st.line(), 1));
    p.setBrush(Style::mix(st.paperHi(), st.accent(), 0.05 * m_hover.value()));
    p.drawRoundedRect(r, rad, rad);
    if (hasFocus() && keyboardFocus())
        st.focusRing(p, r, rad);
    Item cur;
    for (const Item &it : m_items)
        if (it.id == m_current)
            cur = it;
    p.setPen(st.ink());
    p.setFont(st.font(14, QFont::DemiBold));
    p.drawText(r.adjusted(14, 0, -40, 0), Qt::AlignLeft | Qt::AlignVCenter, cur.label);
    p.setPen(st.inkSoft());
    p.setFont(st.font(13));
    p.drawText(r.adjusted(14, 0, -40, 0), Qt::AlignRight | Qt::AlignVCenter, cur.detail);
    // The chevron, flipping over while open.
    const QPointF c(r.right() - 20, r.center().y());
    const qreal flip = isOpen() ? -1 : 1;
    p.setPen(QPen(st.accent(), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPolyline(QPolygonF({c + QPointF(-5, -2.5 * flip), c + QPointF(0, 2.5 * flip), c + QPointF(5, -2.5 * flip)}));
}

// ------------------------------------------------------------------ ChipRow

ChipRow::ChipRow(QWidget *parent) : Tactile(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
}

void ChipRow::setChips(const QList<Chip> &chips) {
    m_chips = chips;
    updateGeometry();
    update();
}

void ChipRow::setCurrent(const QString &id) {
    m_current = id;
    update();
}

// Each chip as wide as its label in bold (so picking one never clips it),
// and at least 70 pixels.
static qreal chipWidth(const QString &label) {
    return qMax<qreal>(70, QFontMetricsF(Style::get().font(13, QFont::Bold)).horizontalAdvance(label) + 26);
}

QSize ChipRow::sizeHint() const {
    qreal w = 0;
    for (const Chip &c : m_chips)
        w += chipWidth(c.label) + 8;
    return {int(std::ceil(w)), 38};
}

QRectF ChipRow::chipRect(int index) const {
    const qreal gap = 8;
    qreal x = 0;
    for (int i = 0; i < index; ++i)
        x += chipWidth(m_chips[i].label) + gap;
    const qreal w = chipWidth(m_chips[index].label);
    if (isRightToLeft())
        x = width() - x - w;
    return QRectF(x + 1, 3, w, 32);
}

void ChipRow::mouseMoveEvent(QMouseEvent *event) {
    int hot = -1;
    for (int i = 0; i < m_chips.size(); ++i)
        if (chipRect(i).contains(event->position()))
            hot = i;
    if (hot != m_hot) {
        m_hot = hot;
        setCursor(hot >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void ChipRow::mouseReleaseEvent(QMouseEvent *event) {
    for (int i = 0; i < m_chips.size(); ++i)
        if (chipRect(i).contains(event->position()) && m_chips[i].id != m_current) {
            m_current = m_chips[i].id;
            update();
            emit picked(m_current);
        }
}

void ChipRow::keyPressEvent(QKeyEvent *event) {
    if (event->key() != Qt::Key_Left && event->key() != Qt::Key_Right) {
        Tactile::keyPressEvent(event);
        return;
    }
    int i = 0;
    for (int k = 0; k < m_chips.size(); ++k)
        if (m_chips[k].id == m_current)
            i = k;
    const int step = (event->key() == Qt::Key_Right) != isRightToLeft() ? 1 : -1;
    const int next = qBound(0, i + step, int(m_chips.size()) - 1);
    if (next != i) {
        m_current = m_chips[next].id;
        update();
        emit picked(m_current);
    }
}

void ChipRow::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < m_chips.size(); ++i) {
        const QRectF r = chipRect(i);
        const bool on = m_chips[i].id == m_current;
        p.setPen(on ? Qt::NoPen : QPen(i == m_hot ? st.inkSoft() : st.line(), 1));
        p.setBrush(on ? st.accent() : i == m_hot ? Style::mix(st.paperHi(), st.accent(), 0.08) : st.paperHi());
        p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
        if (on && hasFocus() && keyboardFocus())
            st.focusRing(p, r, r.height() / 2);
        p.setPen(on ? st.onAccent() : st.ink());
        p.setFont(st.font(13, on ? QFont::Bold : QFont::Normal));
        p.drawText(r, Qt::AlignCenter, m_chips[i].label);
    }
}

// ---------------------------------------------------------- DisplayManager

namespace {
// The drop-down's handle: "Displays", what's connected, and a chevron.
class DropHeader : public Tactile {
public:
    DropHeader(std::function<void()> toggle, std::function<QString()> summary, std::function<qreal()> open)
        : m_toggle(std::move(toggle)), m_summary(std::move(summary)), m_open(std::move(open)) {
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        setMinimumHeight(64);
        setAccessibleName(tr("Displays"));
    }
    void spring(Spring *s) { follow(s); }

protected:
    void mouseReleaseEvent(QMouseEvent *) override { m_toggle(); }
    void keyPressEvent(QKeyEvent *e) override {
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space)
            m_toggle();
        else
            Tactile::keyPressEvent(e);
    }
    void paintEvent(QPaintEvent *) override {
        const Style &st = Style::get();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const bool rtl = isRightToLeft();
        const QRectF r = QRectF(rect()).adjusted(4, 4, -4, -4);
        if (hasFocus() && keyboardFocus())
            st.focusRing(p, r, 6);
        p.setPen(st.ink());
        p.setFont(st.font(15, QFont::DemiBold));
        p.drawText(r.adjusted(16, 6, -56, 0), Qt::AlignLeft | Qt::AlignTop, tr("Displays"));
        p.setPen(st.inkSoft());
        p.setFont(st.font(13));
        p.drawText(r.adjusted(16, 0, -56, -6), Qt::AlignLeft | Qt::AlignBottom, m_summary());
        // A chevron that turns over as the card drops open.
        const qreal t = qBound<qreal>(0, m_open(), 1);
        const QPointF c(rtl ? r.left() + 28 : r.right() - 28, r.center().y());
        p.save();
        p.translate(c);
        p.rotate(180 * t);
        p.setPen(QPen(st.accent(), 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(QPolygonF({QPointF(-7, -3.5), QPointF(0, 3.5), QPointF(7, -3.5)}));
        p.restore();
    }

private:
    std::function<void()> m_toggle;
    std::function<QString()> m_summary;
    std::function<qreal()> m_open;
};
} // namespace

DisplayManager::DisplayManager(OrigamiClient *client, QWidget *parent) : QWidget(parent), m_client(client) {
    auto *card = new Card;
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(card);
    auto *col = new QVBoxLayout(card);
    col->setContentsMargins(8, 8, 8, 8);
    col->setSpacing(0);

    auto *header = new DropHeader([this] { setOpen(!m_open); }, [this] { return summary(); },
                                  [this] { return m_drop.value(); });
    header->spring(&m_drop);
    m_header = header;
    col->addWidget(header);

    m_body = new QWidget;
    auto *body = new QVBoxLayout(m_body);
    body->setContentsMargins(16, 10, 16, 14);
    body->setSpacing(10);
    m_arranger = new DisplayArranger(client);
    m_arranger->setAccessibleName(tr("Display arrangement"));
    m_arranger->setMinimumHeight(200);
    body->addWidget(m_arranger);
    body->addWidget(new Ink(tr("Drag a display to arrange them; it snaps against the others. Click one to set it up."), 12,
                            QFont::Normal, Ink::Faint));

    const auto label = [](const QString &text) { return new Ink(text.toUpper(), 11, QFont::Bold, Ink::Faint); };
    body->addSpacing(6);
    auto *modeRow = new QHBoxLayout;
    modeRow->setContentsMargins(0, 0, 0, 0);
    modeRow->setSpacing(12);
    auto *resCol = new QVBoxLayout;
    resCol->setSpacing(6);
    resCol->addWidget(label(tr("Resolution")));
    m_resolutions = new PaperDropdown;
    m_resolutions->setAccessibleName(tr("Resolution"));
    resCol->addWidget(m_resolutions);
    auto *hzCol = new QVBoxLayout;
    hzCol->setSpacing(6);
    hzCol->addWidget(label(tr("Refresh rate")));
    m_modes = new PaperDropdown;
    m_modes->setAccessibleName(tr("Refresh rate"));
    hzCol->addWidget(m_modes);
    modeRow->addLayout(resCol, 3);
    modeRow->addLayout(hzCol, 2);
    body->addLayout(modeRow);
    body->addSpacing(4);
    body->addWidget(label(tr("Scale")));
    m_scales = new ChipRow;
    m_scales->setAccessibleName(tr("Scale"));
    body->addWidget(m_scales);
    body->addSpacing(4);
    body->addWidget(label(tr("Rotation")));
    m_rotations = new ChipRow;
    m_rotations->setAccessibleName(tr("Rotation"));
    m_rotations->setChips({{"0", tr("0°")}, {"90", tr("90°")}, {"180", tr("180°")}, {"270", tr("270°")}});
    body->addWidget(m_rotations);

    // Keep it, or it goes back by itself.
    m_ask = new QWidget;
    auto *askRow = new QHBoxLayout(m_ask);
    askRow->setContentsMargins(0, 8, 0, 0);
    m_askText = new Ink(QString(), 13, QFont::DemiBold);
    askRow->addWidget(m_askText, 1);
    auto *back = new PaperButton(tr("Go back"));
    auto *keepButton = new PaperButton(tr("Keep"), true);
    askRow->addWidget(back);
    askRow->addSpacing(6);
    askRow->addWidget(keepButton);
    connect(back, &PaperButton::clicked, this, &DisplayManager::goBack);
    connect(keepButton, &PaperButton::clicked, this, &DisplayManager::keep);
    m_ask->hide();
    body->addWidget(m_ask);
    // Clip the reveal without compressing the arrangement and control rows.
    auto *reveal = new QWidget;
    reveal->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto *clip = new QVBoxLayout(reveal);
    clip->setContentsMargins(0, 0, 0, 0);
    clip->setSizeConstraint(QLayout::SetNoConstraint);
    clip->addWidget(m_body, 0, Qt::AlignTop);
    col->addWidget(reveal);

    m_tick.setInterval(1000);
    connect(&m_tick, &QTimer::timeout, this, [this] {
        if (--m_left <= 0)
            goBack();
        else
            m_askText->setText(tr("Keep these display settings? Going back in %n s", "", m_left));
    });

    const auto updateReveal = [this, reveal](qreal value) {
        const int fullHeight = m_body->sizeHint().height();
        m_body->setMinimumHeight(fullHeight);
        const int height = qRound(qBound<qreal>(0, value, 1) * fullHeight);
        reveal->setMaximumHeight(height);
        reveal->setVisible(height > 0);
        // Propagate the new height to the scroll content in this frame. Queued
        // layout requests can otherwise leave each ancestor a frame behind.
        QWidget *content = reveal;
        while (QWidget *parent = content->parentWidget()) {
            if (!parent->layout())
                break;
            content = parent;
            content->layout()->invalidate();
        }
        content->layout()->activate();
    };
    connect(&m_drop, &Spring::changed, this, updateReveal);
    connect(&m_drop, &Spring::settled, this, [this, reveal] {
        // Allow the confirmation row to change the open height.
        m_body->setMinimumHeight(0);
        if (m_open)
            reveal->setMaximumHeight(QWIDGETSIZE_MAX);
    });
    updateReveal(0);

    connect(client, &OrigamiClient::displaysChanged, this, &DisplayManager::refresh);
    connect(m_arranger, &DisplayArranger::selectedChanged, this, &DisplayManager::refresh);
    connect(m_arranger, &DisplayArranger::arranged, this, [this](const QString &layout) {
        const QString before = DisplayArranger::layout(m_client->displays());
        m_client->arrangeDisplays(layout);
        if (!m_undoing) {
            m_undo = [this, before] { m_client->arrangeDisplays(before); };
            m_left = 12;
            m_askText->setText(tr("Keep these display settings? Going back in %n s", "", m_left));
            m_ask->show();
            m_tick.start();
        }
    });
    connect(m_resolutions, &PaperDropdown::picked, this, [this](const QString &dims) {
        if (const Screen *d = chosen()) {
            QString best;
            double bestRate = -1;
            for (const QString &m : d->modes) {
                if (m.section('@', 0, 0) != dims)
                    continue;
                const double r = m.section('@', 1).remove("Hz").toDouble();
                if (r > bestRate) {
                    bestRate = r;
                    best = m;
                }
            }
            if (!best.isEmpty())
                change("mode", best, d->mode());
        }
    });
    connect(m_modes, &PaperDropdown::picked, this, [this](const QString &mode) {
        if (const Screen *d = chosen())
            change("mode", mode, d->mode());
    });
    connect(m_scales, &ChipRow::picked, this, [this](const QString &scale) {
        if (const Screen *d = chosen())
            change("scale", scale, scaleId(d->scale));
    });
    connect(m_rotations, &ChipRow::picked, this, [this](const QString &deg) {
        if (const Screen *d = chosen())
            change("rotation", deg, QString::number(d->transform % 4 * 90));
    });
    connect(client, &OrigamiClient::displaysApplied, this, [this](bool ok, const QString &error) {
        if (!ok) {
            m_tick.stop();
            m_left = 0;
            m_ask->hide();
            m_undo = {};
            emit said(tr("Couldn't change the display: %1").arg(error), true);
        }
    });
    refresh();
}

void DisplayManager::setOpen(bool open) {
    m_open = open;
    if (open)
        m_client->refreshDisplays();
    m_drop.setTarget(open ? 1 : 0);
}

const Screen *DisplayManager::chosen() const {
    for (const Screen &d : m_client->displays())
        if (d.name == m_arranger->selected())
            return &d;
    return nullptr;
}

QString DisplayManager::summary() const {
    const auto &all = m_client->displays();
    if (all.isEmpty())
        return tr("None found yet");
    const Screen *d = chosen();
    if (!d)
        d = &all.first();
    return tr("%n displays", "", int(all.size())) + QStringLiteral(" · ")
           + tr("%1 %2 at %3").arg(ltr(d->name), pixels(d->width, d->height), hz(d->refresh));
}

QList<double> DisplayManager::scalesFor(const Screen &d) {
    QList<double> out;
    for (double s : {1.0, 1.25, 4.0 / 3.0, 1.5, 1.6, 5.0 / 3.0, 1.75, 2.0, 2.5, 3.0}) {
        const double w = d.width / s, h = d.height / s;
        if (qAbs(w - qRound(w)) < 0.01 && qAbs(h - qRound(h)) < 0.01)
            out << s;
    }
    if (std::none_of(out.begin(), out.end(), [&](double s) { return qAbs(s - d.scale) < 0.001; }))
        out << d.scale;
    std::sort(out.begin(), out.end());
    return out;
}

void DisplayManager::refresh() {
    m_header->update();
    const Screen *d = chosen();
    m_resolutions->setEnabled(d);
    m_modes->setEnabled(d);
    m_scales->setEnabled(d);
    m_rotations->setEnabled(d);
    if (!d)
        return;

    const QString curMode = d->mode();
    const QString curDims = curMode.isEmpty() ? QStringLiteral("%1x%2").arg(d->width).arg(d->height) : curMode.section('@', 0, 0);

    // Group modes by resolution and deduplicate identical rounded Hz (e.g. 59.94 vs 60.00 Hz).
    struct ModeInfo {
        QString mode;
        double rate = 0;
        int roundedHz = 0;
    };
    QStringList dimOrder;
    QMap<QString, QList<ModeInfo>> byDims;
    for (const QString &m : d->modes) {
        const QString dims = m.section('@', 0, 0);
        const double rate = m.section('@', 1).remove("Hz").toDouble();
        const int rHz = qRound(rate);
        if (!byDims.contains(dims))
            dimOrder << dims;
        auto &list = byDims[dims];
        int existing = -1;
        for (int i = 0; i < list.size(); ++i)
            if (list[i].roundedHz == rHz) {
                existing = i;
                break;
            }
        if (existing < 0) {
            list << ModeInfo{m, rate, rHz};
        } else if (m == curMode || (list[existing].mode != curMode && rate > list[existing].rate)) {
            list[existing] = ModeInfo{m, rate, rHz};
        }
    }

    // Sort resolutions largest pixel area first.
    std::stable_sort(dimOrder.begin(), dimOrder.end(), [](const QString &a, const QString &b) {
        const qint64 areaA = qint64(a.section('x', 0, 0).toInt()) * a.section('x', 1).toInt();
        const qint64 areaB = qint64(b.section('x', 0, 0).toInt()) * b.section('x', 1).toInt();
        return areaA > areaB;
    });

    QList<PaperDropdown::Item> resItems;
    for (const QString &dims : dimOrder) {
        auto &rates = byDims[dims];
        std::sort(rates.begin(), rates.end(), [](const ModeInfo &a, const ModeInfo &b) { return a.rate > b.rate; });
        const double topRate = rates.isEmpty() ? 0 : rates.first().rate;
        resItems << PaperDropdown::Item{dims, pixels(dims.section('x', 0, 0).toInt(), dims.section('x', 1).toInt()),
                                        topRate > 0 ? tr("up to %1").arg(hz(topRate)) : QString()};
    }
    m_resolutions->setItems(resItems);
    m_resolutions->setCurrent(curDims);

    QList<PaperDropdown::Item> hzItems;
    for (const ModeInfo &mi : byDims.value(curDims))
        hzItems << PaperDropdown::Item{mi.mode, hz(mi.rate), QString()};
    m_modes->setItems(hzItems);
    m_modes->setCurrent(curMode);

    QList<ChipRow::Chip> scales;
    for (double s : scalesFor(*d))
        scales << ChipRow::Chip{scaleId(s), ltr(QLocale().toString(s, 'g', 3) + QStringLiteral("×"))};
    m_scales->setChips(scales);
    m_scales->setCurrent(scaleId(d->scale));
    m_rotations->setCurrent(QString::number(d->transform % 4 * 90));
}

void DisplayManager::change(const QString &what, const QString &value, const QString &before) {
    const Screen *d = chosen();
    if (!d)
        return;
    const QString name = d->name;
    m_client->setDisplay(name, what, value);
    if (m_undoing)
        return;
    m_undo = [this, name, what, before] { m_client->setDisplay(name, what, before); };
    m_left = 12;
    m_askText->setText(tr("Keep these display settings? Going back in %n s", "", m_left));
    m_ask->show();
    m_tick.start();
}

void DisplayManager::keep() {
    m_tick.stop();
    m_left = 0;
    m_undo = {};
    m_ask->hide();
    emit said(tr("Display settings kept"), false);
}

void DisplayManager::goBack() {
    m_tick.stop();
    m_left = 0;
    m_ask->hide();
    if (m_undo) {
        m_undoing = true;
        std::exchange(m_undo, {})();
        m_undoing = false;
        emit said(tr("Display settings put back"), false);
    }
}
