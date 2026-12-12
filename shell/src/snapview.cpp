#include "snapview.h"

#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>

#include "style.h"

static constexpr qreal kPad = 22, kMiniW = 132, kMiniH = 80, kGap = 18, kTitle = 44, kRowH = 44;
static constexpr int kMaxCols = 6;

static int layoutCols(int count) { return qBound(1, count, kMaxCols); }
static int layoutRows(int count) { return qMax(1, (count + kMaxCols - 1) / kMaxCols); }
static qreal layoutsHeight(int count) {
    const int rows = layoutRows(count);
    return rows * kMiniH + (rows - 1) * kGap;
}

SnapView::SnapView(QWidget *parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAccessibleName(tr("Snap layouts"));
}

void SnapView::setLayouts(const QList<Layout> &layouts) {
    m_layouts = layouts;
    m_layout = m_zone = 0;
    updateGeometry();
    update();
}

void SnapView::setFrames(const QList<Frame> &frames) {
    m_frames = frames;
    update();
}

QSize SnapView::sizeHint() const {
    const int n = qMax(1, int(m_layouts.size()));
    const int cols = layoutCols(n);
    const qreal w = kPad * 2 + cols * kMiniW + (cols - 1) * kGap;
    qreal h = kPad * 2 + kTitle + layoutsHeight(n);
    if (isFilling())
        h += 16 + qMin<qsizetype>(6, waiting().size()) * kRowH;
    return QSize(int(w), int(h));
}

QRectF SnapView::miniRect(int layout) const {
    const int col = layout % kMaxCols;
    const int row = layout / kMaxCols;
    return QRectF(kPad + col * (kMiniW + kGap), kPad + kTitle + row * (kMiniH + kGap), kMiniW, kMiniH);
}

QRectF SnapView::zoneRect(int layout, int zone) const {
    const QRectF m = miniRect(layout).adjusted(4, 4, -4, -4);
    const QRectF f = m_layouts[layout].zones[zone];
    return QRectF(m.left() + f.left() * m.width(), m.top() + f.top() * m.height(), f.width() * m.width(),
                  f.height() * m.height())
        .adjusted(2, 2, -2, -2);
}

QRectF SnapView::frameRowRect(int row) const {
    return QRectF(kPad, kPad + kTitle + layoutsHeight(int(m_layouts.size())) + 16 + row * kRowH, width() - 2 * kPad,
                  kRowH - 6);
}

QList<SnapView::Frame> SnapView::waiting() const {
    QList<Frame> out;
    for (const Frame &f : m_frames)
        if (!f.focused && !m_placed.contains(f.address))
            out << f;
    return out;
}

void SnapView::pick(int layout, int zone) {
    if (layout < 0 || layout >= m_layouts.size() || zone < 0 || zone >= m_layouts[layout].zones.size())
        return;
    m_layout = layout;
    m_zone = zone;
    emit put(m_layouts[layout].name, zone, QString());
    m_filled = {zone};
    nextToFill();
}

void SnapView::nextToFill() {
    m_filling = -1;
    m_row = 0;
    if (!waiting().isEmpty())
        for (int z = 0; z < m_layouts[m_layout].zones.size(); ++z)
            if (!m_filled.contains(z)) {
                m_filling = z;
                break;
            }
    updateGeometry();
    if (QWidget *w = window())
        w->update();
    update();
    if (m_filling < 0)
        emit finished();
}

void SnapView::fill(int row) {
    const QList<Frame> left = waiting();
    if (m_filling < 0 || row < 0 || row >= left.size())
        return;
    emit put(m_layouts[m_layout].name, m_filling, left[row].address);
    m_placed << left[row].address;
    m_filled << m_filling;
    nextToFill();
}

void SnapView::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        emit finished();
        return;
    }
    // G before anything is placed: the last snap group, back together.
    if (event->key() == Qt::Key_G && !isFilling()) {
        emit restoreGroup();
        return;
    }
    if (m_layouts.isEmpty())
        return;
    if (isFilling()) {
        const int n = int(qMin<qsizetype>(6, waiting().size()));
        if (event->key() == Qt::Key_Down || event->key() == Qt::Key_Tab)
            m_row = (m_row + 1) % n;
        else if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Backtab)
            m_row = (m_row + n - 1) % n;
        else if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Space)
            fill(m_row);
        update();
        return;
    }
    const int zones = int(m_layouts[m_layout].zones.size());
    switch (event->key()) {
    case Qt::Key_Right:
        if (m_zone + 1 < zones)
            ++m_zone;
        else if (m_layout + 1 < m_layouts.size()) {
            ++m_layout;
            m_zone = 0;
        }
        break;
    case Qt::Key_Left:
        if (m_zone > 0)
            --m_zone;
        else if (m_layout > 0) {
            --m_layout;
            m_zone = int(m_layouts[m_layout].zones.size()) - 1;
        }
        break;
    case Qt::Key_Down:
        if (m_layout + kMaxCols < m_layouts.size()) {
            m_layout += kMaxCols;
            m_zone = 0;
        }
        break;
    case Qt::Key_Up:
        if (m_layout >= kMaxCols) {
            m_layout -= kMaxCols;
            m_zone = 0;
        }
        break;
    case Qt::Key_Tab:
        m_layout = (m_layout + 1) % int(m_layouts.size());
        m_zone = 0;
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        pick(m_layout, m_zone);
        return;
    default:
        QWidget::keyPressEvent(event);
        return;
    }
    update();
}

void SnapView::mouseMoveEvent(QMouseEvent *event) {
    const QPointF at = event->position();
    if (isFilling()) {
        for (int r = 0; r < qMin<qsizetype>(6, waiting().size()); ++r)
            if (frameRowRect(r).contains(at) && r != m_row) {
                m_row = r;
                update();
            }
        return;
    }
    for (int l = 0; l < m_layouts.size(); ++l)
        for (int z = 0; z < m_layouts[l].zones.size(); ++z)
            if (zoneRect(l, z).contains(at) && (l != m_layout || z != m_zone)) {
                m_layout = l;
                m_zone = z;
                update();
            }
}

void SnapView::mouseReleaseEvent(QMouseEvent *event) {
    const QPointF at = event->position();
    if (isFilling()) {
        for (int r = 0; r < qMin<qsizetype>(6, waiting().size()); ++r)
            if (frameRowRect(r).contains(at))
                fill(r);
        return;
    }
    for (int l = 0; l < m_layouts.size(); ++l)
        for (int z = 0; z < m_layouts[l].zones.size(); ++z)
            if (zoneRect(l, z).contains(at)) {
                pick(l, z);
                return;
            }
}

void SnapView::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF card = QRectF(rect()).adjusted(1, 1, -1, -1);
    p.setPen(QPen(Style::alpha(st.ink(), 0.15), 1));
    p.setBrush(st.paper());
    p.drawRoundedRect(card, 10, 10);

    p.setPen(st.ink());
    p.setFont(st.font(15, QFont::DemiBold));
    const QString title = isFilling() ? tr("Fill the next zone") : tr("Snap the frame");
    p.drawText(QRectF(kPad, kPad - 4, width() - 2 * kPad, 26), Qt::AlignLeft | Qt::AlignVCenter, title);
    p.setPen(st.inkSoft());
    p.setFont(st.font(12));
    p.drawText(QRectF(kPad, kPad - 4, width() - 2 * kPad, 26), Qt::AlignRight | Qt::AlignVCenter,
               isFilling() ? tr("Up and down to choose · Enter to place · Esc to finish")
                           : tr("Arrows to choose · Enter to snap · G for your last group · Esc to close"));

    for (int l = 0; l < m_layouts.size(); ++l) {
        const QRectF m = miniRect(l);
        p.setPen(QPen(Style::alpha(st.ink(), 0.25), 1));
        p.setBrush(Style::alpha(st.ink(), 0.05));
        p.drawRoundedRect(m, 6, 6);
        for (int z = 0; z < m_layouts[l].zones.size(); ++z) {
            const bool here = l == m_layout && (isFilling() ? z == m_filling : z == m_zone);
            const bool done = isFilling() && l == m_layout && m_filled.contains(z);
            p.setPen(Qt::NoPen);
            p.setBrush(here ? st.accent() : done ? Style::alpha(st.accent(), 0.35) : Style::alpha(st.ink(), 0.16));
            p.drawRoundedRect(zoneRect(l, z), 3, 3);
        }
    }

    if (!isFilling())
        return;
    const QList<Frame> left = waiting();
    for (int r = 0; r < qMin<qsizetype>(6, left.size()); ++r) {
        const QRectF row = frameRowRect(r);
        if (r == m_row) {
            p.setPen(Qt::NoPen);
            p.setBrush(Style::alpha(st.accent(), 0.18));
            p.drawRoundedRect(row, 6, 6);
        }
        p.setPen(st.ink());
        p.setFont(st.font(13, QFont::DemiBold));
        p.drawText(row.adjusted(12, 0, -12, 0), Qt::AlignLeft | Qt::AlignVCenter, left[r].appClass);
        p.setPen(st.inkSoft());
        p.setFont(st.font(12));
        const QString t = p.fontMetrics().elidedText(left[r].title, Qt::ElideRight, int(row.width() * 0.65));
        p.drawText(row.adjusted(12, 0, -12, 0), Qt::AlignRight | Qt::AlignVCenter, t);
    }
}
