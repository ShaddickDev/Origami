#include "barview.h"
#include "prismmark.h"

#include <QDateTime>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include "settings.h"
#include "style.h"

static const qreal kPad = 8, kPrism = 22, kChip = 26, kChipGap = 4, kSliver = 3;

BarView::BarView(OrigamiClient *client, Settings *settings, const QString &monitor, QWidget *parent)
    : Tactile(parent), m_client(client), m_settings(settings), m_monitor(monitor) {
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    for (Spring *s : {&m_tab, &m_tabLen, &m_reveal})
        follow(s);
    m_reveal.snap(1);
    connect(client, &OrigamiClient::stateChanged, this, [this] {
        syncActive(true);
        if (barStyle() == "island")
            emit shapeChanged();
        update();
    });
    connect(settings, &Settings::changed, this, [this](const QString &key) {
        if (key == "bar.autohide")
            m_reveal.setTarget(m_settings->boolValue(key) && !underMouse() ? 0 : 1);
        if (key.startsWith("bar.") || key.startsWith("glass."))
            emit shapeChanged();
        syncActive(false);
        updateMask();
        update();
    });
    connect(&m_reveal, &Spring::changed, this, &BarView::updateMask);
    // The clock wakes as each minute turns over, never more often.
    m_clock.setSingleShot(true);
    connect(&m_clock, &QTimer::timeout, this, &BarView::tick);
    tick();
    m_tuck.setSingleShot(true);
    m_tuck.setInterval(700);
    connect(&m_tuck, &QTimer::timeout, this, [this] {
        if (m_settings->boolValue("bar.autohide"))
            m_reveal.setTarget(0);
    });
    if (m_settings->boolValue("bar.autohide"))
        m_reveal.snap(0);
    syncActive(false);
}

void BarView::setMonitor(const QString &monitor) {
    m_monitor = monitor;
    syncActive(false);
    emit shapeChanged();
    update();
}

QString BarView::edge() const { return m_settings->text("bar.position"); }
QString BarView::barStyle() const { return m_settings->text("bar.style"); }
bool BarView::vertical() const { return edge() == "left" || edge() == "right"; }
int BarView::gap() const { return barStyle() == "strip" ? 0 : 6; }

QList<BarView::Chip> BarView::chips() const {
    QList<Chip> out;
    for (const auto &w : m_client->state().workspaces)
        if (!w.special && (m_monitor.isEmpty() || w.monitor == m_monitor))
            out.append({w.id, w.name, w.active, w.windows});
    return out;
}

QString BarView::title() const {
    if (vertical())
        return {};
    for (const auto &w : m_client->state().windows)
        if (w.focused && (m_monitor.isEmpty() || w.monitor == m_monitor))
            return w.title.isEmpty() ? w.appId : w.title;
    return {};
}

QString BarView::clock() const {
    const QTime t = QTime::currentTime();
    return vertical() ? t.toString("HH\nmm") : QLocale().toString(t, QLocale::ShortFormat);
}

void BarView::tick() {
    update();
    const QTime now = QTime::currentTime();
    m_clock.start((60 - now.second()) * 1000 - now.msec() + 50);
}

int BarView::contentLength() const {
    const Style &st = Style::get();
    const int n = int(chips().size());
    qreal len = kPad + kPrism + 12 + n * kChip + qMax(0, n - 1) * kChipGap + 12;
    const QString t = title();
    if (!t.isEmpty())
        len += qMin<qreal>(320, QFontMetricsF(st.font(13)).horizontalAdvance(t)) + 16;
    len += vertical() ? 34 : QFontMetricsF(st.font(13, QFont::DemiBold)).horizontalAdvance(clock()) + kPad + 4;
    return int(std::ceil(len));
}

QSize BarView::wanted(const QSize &screen) const {
    const int across = thickness() + gap();
    const QString s = barStyle();
    const int length = s == "island" ? qMin(contentLength(), vertical() ? screen.height() : screen.width())
                                     : (vertical() ? screen.height() : screen.width());
    return vertical() ? QSize(across, length) : QSize(length, across);
}

QRectF BarView::panel() const {
    // The bar's own rectangle inside the window, slid off the edge as it tucks.
    const qreal g = gap(), t = thickness();
    const qreal hide = (t + g - kSliver) * (1 - m_reveal.value());
    const QString e = edge();
    const qreal side = barStyle() == "floating" ? g : 0;
    QRectF r;
    if (e == "top")
        r = QRectF(side, g - hide, width() - 2 * side, t);
    else if (e == "bottom")
        r = QRectF(side, height() - g - t + hide, width() - 2 * side, t);
    else if (e == "left")
        r = QRectF(g - hide, side, t, height() - 2 * side);
    else
        r = QRectF(width() - g - t + hide, side, t, height() - 2 * side);
    return r;
}

// A slot along the bar, from its start.
QRectF BarView::along(qreal start, qreal length) const {
    const QRectF p = panel();
    if (vertical())
        return QRectF(p.left() + (p.width() - qMin(length, p.width() - 8)) / 2, p.top() + start, qMin(length, p.width() - 8), length);
    return QRectF(p.left() + start, p.top() + (p.height() - qMin(length, p.height() - 8)) / 2, length, qMin(length, p.height() - 8));
}

QRectF BarView::prismRect() const { return along(kPad, kPrism); }

QRectF BarView::chipRect(const QString &workspace) const {
    const QList<Chip> list = chips();
    qreal at = kPad + kPrism + 12;
    for (const Chip &c : list) {
        if (c.id == workspace)
            return along(at, kChip);
        at += kChip + kChipGap;
    }
    return {};
}

void BarView::syncActive(bool animate) {
    for (const Chip &c : chips())
        if (c.active) {
            const QRectF r = chipRect(c.id);
            const qreal pos = vertical() ? r.top() - panel().top() : r.left() - panel().left();
            if (animate && m_tab.value() > 0) {
                m_tab.setTarget(pos);
            } else {
                m_tab.snap(pos);
            }
            m_tabLen.setTarget(kChip);
            return;
        }
}

void BarView::resizeEvent(QResizeEvent *event) {
    Tactile::resizeEvent(event);
    updateMask();
}

void BarView::updateMask() {
    // When autohide is off (or the bar is fully revealed), clear the mask so
    // an island bar can grow freely without clipping.
    if (!m_settings->boolValue("bar.autohide") || m_reveal.value() >= 0.99) {
        clearMask();
        return;
    }
    if (width() <= 0 || height() <= 0)
        return;
    // Tucked away, only the sliver at the edge takes the pointer; the rest of
    // the window lets clicks through to what's under it.
    if (m_reveal.target() < 0.5) {
        const QString e = edge();
        QRect sliver = e == "top" ? QRect(0, 0, width(), kSliver + 2)
                       : e == "bottom" ? QRect(0, height() - kSliver - 2, width(), kSliver + 2)
                       : e == "left" ? QRect(0, 0, kSliver + 2, height())
                                     : QRect(width() - kSliver - 2, 0, kSliver + 2, height());
        setMask(QRegion(sliver));
        return;
    }
    setMask(QRegion(panel().toAlignedRect().adjusted(-1, -1, 1, 1)));
}

void BarView::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = panel();
    const QString s = barStyle();
    const bool glass = m_settings->boolValue("glass.enabled");
    const qreal alpha = glass ? m_settings->intValue("glass.opacity") / 100.0 : 1.0;
    const qreal rad = s == "island" ? (vertical() ? r.width() : r.height()) / 2 : s == "floating" ? qMax<qreal>(st.radius(), 8) : 0;

    // While tucked, a thin line of accent marks where to reach.
    if (m_reveal.value() < 0.05) {
        p.setPen(Qt::NoPen);
        p.setBrush(Style::alpha(st.accent(), 0.5));
        const QString e = edge();
        p.drawRect(e == "top" ? QRectF(0, 0, width(), kSliver) : e == "bottom" ? QRectF(0, height() - kSliver, width(), kSliver)
                   : e == "left" ? QRectF(0, 0, kSliver, height()) : QRectF(width() - kSliver, 0, kSliver, height()));
        return;
    }

    p.setPen(s == "strip" ? Qt::NoPen : QPen(Style::alpha(st.line(), 0.9), 1));
    p.setBrush(Style::alpha(st.ground(), alpha));
    p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);
    if (s == "strip") {
        // A crease along the inner edge.
        p.setPen(QPen(st.line(), 1));
        const QString e = edge();
        if (e == "top")
            p.drawLine(r.bottomLeft(), r.bottomRight());
        else if (e == "bottom")
            p.drawLine(r.topLeft(), r.topRight());
        else if (e == "left")
            p.drawLine(r.topRight(), r.bottomRight());
        else
            p.drawLine(r.topLeft(), r.bottomLeft());
    }

    // The Prism, the still opal (the bar never turns it).
    const QRectF pr = prismRect();
    const qreal lift = m_hot == "prism" ? 1.12 : 1.0;
    PrismMark::paint(p,
                     QRectF(pr.center().x() - pr.width() * lift / 2, pr.center().y() - pr.height() * lift / 2, pr.width() * lift,
                            pr.height() * lift),
                     {}, st.light(), st.ink());

    // Workspaces, with the accent tab sliding under the active one.
    const QList<Chip> list = chips();
    for (const Chip &c : list)
        if (c.active) {
            const QRectF cr = chipRect(c.id);
            const qreal pos = m_tab.value();
            const QRectF tab = vertical() ? QRectF(cr.left(), panel().top() + pos, cr.width(), m_tabLen.value())
                                          : QRectF(panel().left() + pos, cr.top(), m_tabLen.value(), cr.height());
            p.setPen(Qt::NoPen);
            p.setBrush(st.accent());
            p.drawRoundedRect(tab, qMin<qreal>(6, st.smallRadius() + 2), qMin<qreal>(6, st.smallRadius() + 2));
        }
    for (const Chip &c : list) {
        const QRectF cr = chipRect(c.id);
        if (m_hot == c.id && !c.active) {
            p.setPen(Qt::NoPen);
            p.setBrush(Style::alpha(st.ink(), 0.08));
            p.drawRoundedRect(cr, 5, 5);
        }
        p.setPen(c.active ? st.onAccent() : c.windows ? st.ink() : st.inkFaint());
        p.setFont(st.font(12, c.active ? QFont::Bold : QFont::DemiBold));
        p.drawText(cr.adjusted(0, -2, 0, -2), Qt::AlignCenter, c.name);
        if (c.windows && !c.active) {
            p.setPen(Qt::NoPen);
            p.setBrush(st.inkFaint());
            p.drawEllipse(QPointF(cr.center().x(), cr.bottom() - 3), 1.3, 1.3);
        }
    }

    // The focused window, then the clock at the far end.
    const QString clockText = clock();
    p.setFont(st.font(13, QFont::DemiBold));
    const QFontMetricsF cfm(p.font());
    QRectF clockRect;
    if (vertical()) {
        clockRect = QRectF(r.left(), r.bottom() - kPad - 34, r.width(), 34);
    } else {
        const qreal w = cfm.horizontalAdvance(clockText) + 4;
        clockRect = QRectF(r.right() - kPad - w, r.top(), w, r.height());
    }
    p.setPen(st.ink());
    p.drawText(clockRect, Qt::AlignCenter, clockText);

    const QString t = title();
    if (!t.isEmpty()) {
        const qreal start = list.isEmpty() ? kPad + kPrism + 12 : chipRect(list.last().id).right() - r.left() + 16;
        QRectF titleRect(r.left() + start, r.top(), clockRect.left() - r.left() - start - 12, r.height());
        if (s != "island") {
            // Centred in the whole bar when there's room.
            p.setFont(st.font(13));
            const qreal w = qMin<qreal>(QFontMetricsF(p.font()).horizontalAdvance(t), 420);
            const QRectF centred(r.center().x() - w / 2, r.top(), w, r.height());
            if (centred.left() > titleRect.left() && centred.right() < titleRect.right())
                titleRect = centred;
        }
        p.setPen(st.inkSoft());
        p.setFont(st.font(13));
        if (titleRect.width() > 24)
            p.drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft,
                       QFontMetricsF(p.font()).elidedText(t, Qt::ElideRight, titleRect.width()));
    }
}

void BarView::mousePressEvent(QMouseEvent *event) {
    m_pressed = m_hot;
    m_press.setTarget(1);
    event->accept();
}

void BarView::mouseReleaseEvent(QMouseEvent *event) {
    m_press.setTarget(0);
    if (m_pressed.isEmpty() || m_pressed != m_hot)
        return;
    if (m_pressed == "prism")
        emit openApp();
    else
        m_client->focusWorkspace(m_pressed);
    m_pressed.clear();
    event->accept();
}

void BarView::mouseMoveEvent(QMouseEvent *event) {
    QString hot;
    if (prismRect().adjusted(-4, -4, 4, 4).contains(event->position()))
        hot = "prism";
    for (const Chip &c : chips())
        if (chipRect(c.id).contains(event->position()))
            hot = c.id;
    if (hot != m_hot) {
        m_hot = hot;
        setCursor(hot.isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);
        update();
    }
}

void BarView::wheelEvent(QWheelEvent *event) {
    // Scrolling over the bar walks through this screen's workspaces.
    const int delta = event->angleDelta().y() + event->angleDelta().x();
    if (delta == 0)
        return;
    const QList<Chip> list = chips();
    int at = -1;
    for (int i = 0; i < list.size(); ++i)
        if (list[i].active)
            at = i;
    const int step = delta < 0 ? 1 : -1;
    const int next = at + step;
    if (at >= 0 && next >= 0 && next < list.size())
        m_client->focusWorkspace(list[next].id);
    event->accept();
}

void BarView::enterEvent(QEnterEvent *event) {
    Tactile::enterEvent(event);
    m_tuck.stop();
    m_reveal.setTarget(1);
    updateMask();
}

void BarView::leaveEvent(QEvent *event) {
    Tactile::leaveEvent(event);
    m_hot.clear();
    if (m_settings->boolValue("bar.autohide"))
        m_tuck.start();
    update();
}
