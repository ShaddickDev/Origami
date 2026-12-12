#include "specimen.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include "style.h"

static const qreal kGap = 16, kLabel = 26;

SpecimenPicker::SpecimenPicker(QWidget *parent) : Tactile(parent) {
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void SpecimenPicker::setOptions(const QList<Option> &options) {
    m_options = options;
    m_cards.clear();
    for (int i = 0; i < options.size(); ++i) {
        Card c{std::make_unique<Spring>(this, 320, 22), std::make_unique<Spring>(this, 260, 18),
               std::make_unique<Spring>(this, 260, 18), std::make_unique<Spring>(this, 300, 18)};
        for (Spring *s : {c.lift.get(), c.tiltX.get(), c.tiltY.get(), c.fold.get()})
            follow(s);
        m_cards.push_back(std::move(c));
    }
    m_current = options.isEmpty() ? -1 : qBound(0, m_current, int(options.size()) - 1);
    updateGeometry();
    update();
}

void SpecimenPicker::setCurrent(const QString &id) {
    for (int i = 0; i < m_options.size(); ++i) {
        if (m_options[i].id != id)
            continue;
        m_current = i;
        for (int j = 0; j < int(m_cards.size()); ++j) {
            const bool on = j == i;
            if (isVisible()) {
                m_cards[j].lift->setTarget(on ? 1 : 0);
                m_cards[j].fold->setTarget(on ? 1 : 0);
            } else {
                m_cards[j].lift->snap(on ? 1 : 0);
                m_cards[j].fold->snap(on ? 1 : 0);
            }
        }
        update();
        return;
    }
}

QString SpecimenPicker::current() const { return m_current >= 0 ? m_options[m_current].id : QString(); }

QSize SpecimenPicker::sizeHint() const {
    const int n = qMax(1, int(m_options.size()));
    return {int(n * 170 + (n - 1) * kGap), int(170 * 0.62 + kLabel + 16)};
}

QRectF SpecimenPicker::cardRect(int index) const {
    const int n = qMax(1, int(m_options.size()));
    const qreal w = qMin<qreal>(210, (width() - 16 - (n - 1) * kGap) / n);
    const qreal h = qMin<qreal>(w * 0.62, height() - kLabel - 16);
    const qreal total = n * w + (n - 1) * kGap;
    const qreal x0 = (width() - total) / 2;
    return QRectF(x0 + index * (w + kGap), 8, w, h);
}

int SpecimenPicker::indexAt(QPointF pos) const {
    for (int i = 0; i < m_options.size(); ++i)
        if (cardRect(i).adjusted(-4, -4, 4, kLabel).contains(pos))
            return i;
    return -1;
}

void SpecimenPicker::choose(int index) {
    if (index < 0 || index >= m_options.size())
        return;
    const bool changed = index != m_current;
    setCurrent(m_options[index].id);
    if (changed) {
        Burst::from(this, cardRect(index).topRight());
        emit picked(m_options[index].id);
    }
}

void SpecimenPicker::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < m_options.size(); ++i) {
        const Card &card = m_cards[i];
        const QRectF r = cardRect(i);
        const bool chosen = i == m_current;
        const qreal lift = card.lift->value();
        const qreal press = i == m_pressed ? m_press.value() : 0;

        p.save();
        // Tilt in perspective about the card's centre, lift, and squash on press.
        QTransform t;
        t.translate(r.center().x(), r.center().y() - lift * 6);
        t.rotate(card.tiltY->value(), Qt::YAxis, 900);
        t.rotate(card.tiltX->value(), Qt::XAxis, 900);
        t.scale(1 - press * 0.04, 1 - press * 0.04);
        t.translate(-r.width() / 2, -r.height() / 2);
        p.setTransform(t);
        const QRectF local(0, 0, r.width(), r.height());
        const qreal rad = st.radius();

        st.shadow(p, local, rad, 0.15 + lift * 0.8);
        // The card, with its corner folded back when chosen.
        const qreal ear = qMin(local.width(), local.height()) * 0.22 * card.fold->value();
        QPainterPath face;
        face.addRoundedRect(local, rad, rad);
        if (ear > 0.5) {
            QPainterPath cut;
            cut.moveTo(local.right() - ear, local.top());
            cut.lineTo(local.right() + 1, local.top() - 1);
            cut.lineTo(local.right() + 1, local.top() + ear);
            cut.closeSubpath();
            face = face.subtracted(cut);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(chosen ? st.paperHi() : st.paper());
        p.drawPath(face);

        p.save();
        p.setClipPath(face);
        if (m_options[i].paint)
            m_options[i].paint(p, local.adjusted(10, 10, -10, -10), chosen);
        // Light skims the card as it tilts.
        QLinearGradient sheen(local.topLeft(), local.bottomRight());
        const qreal glint = qBound<qreal>(0, 0.5 + card.tiltY->value() / 16, 1);
        sheen.setColorAt(qMax<qreal>(0, glint - 0.25), QColor(255, 255, 255, 0));
        sheen.setColorAt(glint, QColor(255, 255, 255, int(28 * m_hover.value())));
        sheen.setColorAt(qMin<qreal>(1, glint + 0.25), QColor(255, 255, 255, 0));
        p.setBrush(sheen);
        p.drawRect(local);
        p.restore();

        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(chosen ? Style::alpha(st.accent(), 0.9) : st.line(), chosen ? 1.5 : 1));
        p.drawPath(face);

        if (ear > 0.5) {
            QPolygonF flap({{local.right() - ear, local.top()}, {local.right(), local.top() + ear},
                            {local.right() - ear, local.top() + ear}});
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 50));
            p.drawPolygon(flap.translated(-1.5, 1.5));
            QLinearGradient back(flap[0], flap[2]);
            back.setColorAt(0, Style::mix(st.accent(), Qt::white, 0.25));
            back.setColorAt(1, st.accent());
            p.setBrush(back);
            p.drawPolygon(flap);
        }
        if (hasFocus() && keyboardFocus() && chosen)
            st.focusRing(p, local, rad);
        p.restore();

        // The name, under the card.
        p.setPen(chosen ? st.ink() : st.inkSoft());
        p.setFont(st.font(13, chosen ? QFont::DemiBold : QFont::Normal));
        p.drawText(QRectF(r.left() - 8, r.bottom() + 8, r.width() + 16, kLabel), Qt::AlignHCenter | Qt::AlignTop,
                   m_options[i].label);
    }
}

void SpecimenPicker::mouseMoveEvent(QMouseEvent *event) {
    const int hit = indexAt(event->position());
    for (int i = 0; i < int(m_cards.size()); ++i) {
        if (i == hit) {
            const QRectF r = cardRect(i);
            const QPointF d = event->position() - r.center();
            m_cards[i].tiltY->setTarget(qBound<qreal>(-1, d.x() / (r.width() / 2), 1) * 12);
            m_cards[i].tiltX->setTarget(-qBound<qreal>(-1, d.y() / (r.height() / 2), 1) * 9);
            if (i != m_current)
                m_cards[i].lift->setTarget(0.45);
        } else {
            m_cards[i].tiltX->setTarget(0);
            m_cards[i].tiltY->setTarget(0);
            if (i != m_current)
                m_cards[i].lift->setTarget(0);
        }
    }
    setCursor(hit >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void SpecimenPicker::leaveEvent(QEvent *event) {
    Tactile::leaveEvent(event);
    for (int i = 0; i < int(m_cards.size()); ++i) {
        m_cards[i].tiltX->setTarget(0);
        m_cards[i].tiltY->setTarget(0);
        if (i != m_current)
            m_cards[i].lift->setTarget(0);
    }
}

void SpecimenPicker::mousePressEvent(QMouseEvent *event) {
    m_pressed = indexAt(event->position());
    if (m_pressed >= 0)
        m_press.setTarget(1);
}

void SpecimenPicker::mouseReleaseEvent(QMouseEvent *event) {
    m_press.setTarget(0);
    const int hit = indexAt(event->position());
    if (hit >= 0 && hit == m_pressed)
        choose(hit);
    m_pressed = -1;
}

void SpecimenPicker::keyPressEvent(QKeyEvent *event) {
    const bool rtl = layoutDirection() == Qt::RightToLeft;
    if (event->key() == Qt::Key_Right)
        choose(m_current + (rtl ? -1 : 1));
    else if (event->key() == Qt::Key_Left)
        choose(m_current + (rtl ? 1 : -1));
    else
        Tactile::keyPressEvent(event);
}
