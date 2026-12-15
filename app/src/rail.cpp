#include "rail.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

#include "style.h"

static const qreal kRow = 37, kTop = 4, kSectionH = 22, kSectionGap = 7;

static qreal entryTop(const QList<Rail::Entry> &entries, int index) {
    qreal y = kTop;
    for (int i = 0; i <= index && i < entries.size(); ++i) {
        if (!entries[i].section.isEmpty())
            y += (i > 0 ? kSectionGap : 0) + kSectionH;
        if (i < index)
            y += kRow;
    }
    return y;
}

Rail::Rail(QWidget *parent) : Tactile(parent) {
    follow(&m_crease);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    setAccessibleName(tr("Pages"));
}

void Rail::setEntries(const QList<Entry> &entries) {
    m_entries = entries;
    m_lean.clear();
    for (int i = 0; i < entries.size(); ++i) {
        m_lean.push_back(std::make_unique<Spring>(this, 420, 26));
        follow(m_lean.back().get());
    }
    m_current = qBound(0, m_current, int(entries.size()) - 1);
    m_crease.snap(entries.isEmpty() ? kTop : entryTop(m_entries, m_current));
    updateGeometry();
    update();
}

QSize Rail::sizeHint() const {
    if (m_entries.isEmpty())
        return {210, int(kTop + 8)};
    return {210, int(entryTop(m_entries, int(m_entries.size()) - 1) + kRow + 8)};
}

QRectF Rail::entryRect(int index) const { return QRectF(10, entryTop(m_entries, index), width() - 20, kRow - 4); }

int Rail::indexAt(QPointF pos) const {
    for (int i = 0; i < m_entries.size(); ++i)
        if (entryRect(i).contains(pos))
            return i;
    return -1;
}

void Rail::setCurrent(int index) {
    if (index < 0 || index >= m_entries.size() || index == m_current)
        return;
    m_current = index;
    m_crease.setTarget(entryTop(m_entries, index));
    update();
    emit currentChanged(index);
}

void Rail::glyph(QPainter &p, const QString &id, const QRectF &b, const QColor &color) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    const qreal x = b.left(), y = b.top(), w = b.width(), h = b.height();
    const auto P = [&](qreal u, qreal v) { return QPointF(x + u * w, y + v * h); };
    if (id == "kill") {
        p.drawArc(QRectF(P(0.15, 0.18), P(0.85, 0.88)), 125 * 16, 290 * 16);
        p.drawLine(P(0.5, 0.09), P(0.5, 0.47));
    } else if (id == "home") {
        p.drawPolyline(QPolygonF({P(0.12, 0.5), P(0.5, 0.15), P(0.88, 0.5)}));
        p.drawPolyline(QPolygonF({P(0.24, 0.42), P(0.24, 0.86), P(0.76, 0.86), P(0.76, 0.42)}));
    } else if (id == "spotlight") {
        p.drawEllipse(QRectF(P(0.14, 0.14), P(0.66, 0.66)));
        p.drawLine(P(0.6, 0.6), P(0.88, 0.88));
        p.drawLine(P(0.4, 0.26), P(0.4, 0.54));
        p.drawLine(P(0.26, 0.4), P(0.54, 0.4));
    } else if (id == "bar") {
        p.drawRoundedRect(QRectF(P(0.1, 0.18), P(0.9, 0.82)), 2, 2);
        p.drawLine(P(0.1, 0.34), P(0.9, 0.34));
    } else if (id == "frames" || id == "desktop") {
        p.drawRoundedRect(QRectF(P(0.1, 0.18), P(0.52, 0.82)), 1.5, 1.5);
        p.drawRoundedRect(QRectF(P(0.6, 0.18), P(0.9, 0.46)), 1.5, 1.5);
        p.drawRoundedRect(QRectF(P(0.6, 0.54), P(0.9, 0.82)), 1.5, 1.5);
    } else if (id == "displays") {
        p.drawRoundedRect(QRectF(P(0.1, 0.18), P(0.9, 0.68)), 1.5, 1.5);
        p.drawLine(P(0.5, 0.68), P(0.5, 0.82));
        p.drawLine(P(0.32, 0.84), P(0.68, 0.84));
    } else if (id == "glass" || id == "style") {
        p.drawPolygon(QPolygonF({P(0.5, 0.1), P(0.88, 0.42), P(0.5, 0.9), P(0.12, 0.42)}));
        p.drawLine(P(0.12, 0.42), P(0.88, 0.42));
        p.drawLine(P(0.5, 0.1), P(0.5, 0.9));
    } else if (id == "themes" || id == "appearance" || id == "colours") {
        p.drawEllipse(QRectF(P(0.12, 0.12), P(0.88, 0.88)));
        p.drawEllipse(P(0.38, 0.36), w * 0.06, w * 0.06);
        p.drawEllipse(P(0.62, 0.36), w * 0.06, w * 0.06);
        p.drawEllipse(P(0.34, 0.6), w * 0.06, w * 0.06);
    } else if (id == "wallpapers") {
        p.drawRoundedRect(QRectF(P(0.1, 0.18), P(0.9, 0.82)), 2, 2);
        p.drawPolyline(QPolygonF({P(0.16, 0.76), P(0.42, 0.46), P(0.58, 0.62), P(0.7, 0.5), P(0.86, 0.72)}));
    } else if (id == "shells") {
        p.drawPolygon(QPolygonF({P(0.5, 0.18), P(0.9, 0.38), P(0.5, 0.58), P(0.1, 0.38)}));
        p.drawPolyline(QPolygonF({P(0.1, 0.56), P(0.5, 0.76), P(0.9, 0.56)}));
    } else if (id == "lock") {
        p.drawRoundedRect(QRectF(P(0.2, 0.44), P(0.8, 0.86)), 2, 2);
        QPainterPath arch;
        arch.moveTo(P(0.32, 0.44));
        arch.arcTo(QRectF(P(0.32, 0.14), P(0.68, 0.7)), 180, -180);
        p.drawPath(arch);
    } else if (id == "apps") {
        p.drawRoundedRect(QRectF(P(0.12, 0.14), P(0.45, 0.47)), 2, 2);
        p.drawRoundedRect(QRectF(P(0.55, 0.14), P(0.88, 0.47)), 2, 2);
        p.drawRoundedRect(QRectF(P(0.12, 0.53), P(0.45, 0.86)), 2, 2);
        p.drawRoundedRect(QRectF(P(0.55, 0.53), P(0.88, 0.86)), 2, 2);
#ifdef ORIGAMI_DEV_BUILD
    } else if (id == "ai") {
        QPainterPath star;
        star.moveTo(P(0.50, 0.08));
        star.quadTo(P(0.54, 0.46), P(0.92, 0.50));
        star.quadTo(P(0.54, 0.54), P(0.50, 0.92));
        star.quadTo(P(0.46, 0.54), P(0.08, 0.50));
        star.quadTo(P(0.46, 0.46), P(0.50, 0.08));
        p.drawPath(star);
#endif
    } else if (id == "shortcuts" || id == "controls") {
        p.drawRoundedRect(QRectF(P(0.08, 0.26), P(0.92, 0.74)), 2, 2);
        for (int i = 0; i < 4; ++i)
            p.drawPoint(P(0.24 + i * 0.17, 0.42));
        p.drawLine(P(0.3, 0.6), P(0.7, 0.6));
    } else if (id == "interface") {
        p.drawLine(P(0.5, 0.08), P(0.5, 0.92));
        p.drawLine(P(0.08, 0.5), P(0.92, 0.5));
        p.drawLine(P(0.22, 0.22), P(0.78, 0.78));
        p.drawLine(P(0.78, 0.22), P(0.22, 0.78));
    } else {
        for (int i = 0; i < 3; ++i) {
            const qreal v = 0.25 + i * 0.25;
            p.drawLine(P(0.12, v), P(0.88, v));
            const qreal k = i == 1 ? 0.65 : 0.35;
            p.setBrush(color);
            p.drawEllipse(P(k, v), w * 0.07, w * 0.07);
            p.setBrush(Qt::NoBrush);
        }
    }
    p.restore();
}

void Rail::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal rad = st.smallRadius();
    // Laid out left to right, then mirrored for right-to-left languages. Text
    // keeps its own direction: Qt already puts AlignLeft text on the right.
    const bool rtl = isRightToLeft();
    const auto at = [&](const QRectF &r) {
        return rtl ? QRectF(width() - r.right(), r.top(), r.width(), r.height()) : r;
    };

    // The pulled-out tab, sliding smoothly across rows and section headers.
    const qreal y = m_crease.value();
    const QRectF tab(10, y, width() - 20, kRow - 4);
    st.shadow(p, tab, rad, 0.25);
    p.setPen(Qt::NoPen);
    p.setBrush(st.paperHi());
    p.drawRoundedRect(tab, rad, rad);
    // The crease: a folded strip of accent along the tab's leading edge.
    const QRectF strip = at(QRectF(tab.left(), tab.top() + 6, 4, tab.height() - 12));
    QLinearGradient crease(rtl ? strip.topRight() : strip.topLeft(), rtl ? strip.topLeft() : strip.topRight());
    crease.setColorAt(0, st.accent());
    crease.setColorAt(1, Style::mix(st.accent(), Qt::black, 0.25));
    p.setBrush(crease);
    p.drawRoundedRect(strip, 2, 2);

    for (int i = 0; i < m_entries.size(); ++i) {
        const Entry &e = m_entries[i];
        const qreal lean = m_lean[i]->value();
        const QRectF r = entryRect(i).translated(lean * 5, 0);
        if (!e.section.isEmpty()) {
            const QRectF hdr = at(QRectF(24, entryRect(i).top() - kSectionH, width() - 40, kSectionH - 2));
            p.setPen(st.inkFaint());
            p.setFont(st.font(10, QFont::Bold));
            p.drawText(hdr, Qt::AlignVCenter | Qt::AlignLeft, e.section.toUpper());
        }
        const bool on = i == m_current;
        const QColor ink = on ? st.ink() : e.soon ? st.inkFaint() : st.inkSoft();
        glyph(p, e.id, at(QRectF(r.left() + 14, r.center().y() - 9, 18, 18)), on ? st.accent() : ink);
        qreal pillW = 0;
        if (e.soon) {
            const QString soon = tr("soon");
            p.setFont(st.font(10, QFont::DemiBold));
            const QFontMetricsF fm(p.font());
            pillW = fm.horizontalAdvance(soon) + 12;
            const QRectF pill = at(QRectF(r.right() - pillW - 6, r.center().y() - 8, pillW, 16));
            p.setPen(QPen(st.line(), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(pill, 8, 8);
            p.setPen(st.inkFaint());
            p.drawText(pill, Qt::AlignCenter, soon);
        }
        p.setPen(ink);
        p.setFont(st.font(14, on ? QFont::DemiBold : QFont::Normal));
        const QRectF text = at(r.adjusted(44, 0, -(pillW ? pillW + 12 : 8), 0));
        p.drawText(text, Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetricsF(p.font()).elidedText(e.label, Qt::ElideRight, text.width()));
    }
    if (hasFocus() && keyboardFocus())
        st.focusRing(p, tab, rad);
}

void Rail::mouseMoveEvent(QMouseEvent *event) {
    const int hit = indexAt(event->position());
    if (hit == m_hovered)
        return;
    m_hovered = hit;
    for (int i = 0; i < int(m_lean.size()); ++i)
        m_lean[i]->setTarget(i == hit && i != m_current ? 1 : 0);
    setCursor(hit >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void Rail::leaveEvent(QEvent *event) {
    Tactile::leaveEvent(event);
    m_hovered = -1;
    for (auto &s : m_lean)
        s->setTarget(0);
}

void Rail::mousePressEvent(QMouseEvent *event) {
    const int hit = indexAt(event->position());
    if (hit >= 0) {
        m_lean[hit]->setTarget(0);
        setCurrent(hit);
    }
}

void Rail::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Down)
        setCurrent(qMin(m_current + 1, count() - 1));
    else if (event->key() == Qt::Key_Up)
        setCurrent(qMax(m_current - 1, 0));
    else
        Tactile::keyPressEvent(event);
}
