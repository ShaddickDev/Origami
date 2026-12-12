#include "stage.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

#include "style.h"

static const qreal kRealW = 1920, kRealH = 1200;
// Drawn to true scale a 5 px gap is about a pixel: too thin to see or grab.
// Gaps and corners are drawn this much bigger; the numbers stay true.
static const qreal kZoom = 2.6;

Stage::Stage(QWidget *parent) : Tactile(parent) {
    for (Spring *s : {&m_inShown, &m_outShown, &m_roundShown, &m_borderShown, &m_glow})
        follow(s);
    m_inShown.snap(m_in);
    m_outShown.snap(m_out);
    m_borderShown.snap(m_border);
    setMouseTracking(true);
    // A picture of a real screen: its left is the screen's left in any language.
    setLayoutDirection(Qt::LeftToRight);
    setMinimumSize(320, 210);
    setFocusPolicy(Qt::NoFocus);   // the dials beside it are the keyboard's way in
}

void Stage::setGapsIn(int px) {
    m_in = px;
    m_inShown.setTarget(px);
}
void Stage::setGapsOut(int px) {
    m_out = px;
    m_outShown.setTarget(px);
}
void Stage::setRounding(int px) {
    m_round = px;
    m_roundShown.setTarget(px);
}
void Stage::setBorder(int px) {
    m_border = px;
    m_borderShown.setTarget(px);
}

QRectF Stage::screenRect() const {
    const QRectF area = QRectF(rect()).adjusted(8, 8, -8, -30);
    qreal w = area.width(), h = w * kRealH / kRealW;
    if (h > area.height()) {
        h = area.height();
        w = h * kRealW / kRealH;
    }
    return QRectF(area.center().x() - w / 2, area.top(), w, h);
}

qreal Stage::scale() const { return screenRect().width() / kRealW; }

QList<QRectF> Stage::layout(qreal in, qreal out) const {
    // One main window on the left, two stacked on the right, as tiling does:
    // the outer gap all round, twice the inner gap between windows.
    const QRectF s = screenRect();
    const qreal k = scale();
    const qreal bar = 30 * k;
    const qreal z = k * kZoom;
    const QRectF work = QRectF(s.left() + out * z, s.top() + bar + out * z, s.width() - 2 * out * z,
                               s.height() - bar - 2 * out * z);
    const qreal gap = 2 * in * z;
    const qreal mainW = (work.width() - gap) * 0.55;
    const QRectF main(work.left(), work.top(), mainW, work.height());
    const qreal right = main.right() + gap;
    const qreal stackH = (work.height() - gap) / 2;
    return {main, QRectF(right, work.top(), work.right() - right, stackH),
            QRectF(right, work.top() + stackH + gap, work.right() - right, stackH)};
}

QList<QRectF> Stage::windowRects() const { return layout(m_inShown.value(), m_outShown.value()); }

QPointF Stage::cornerHandle() const {
    const QRectF main = windowRects().value(0);
    const qreal r = qMax<qreal>(m_roundShown.value() * scale() * kZoom, 0);
    return main.topLeft() + QPointF(r, r) * 0.29 + QPointF(7, 7);
}

Stage::Part Stage::partAt(QPointF pos) const {
    const QList<QRectF> w = windowRects();
    if (QLineF(pos, cornerHandle()).length() < 10)
        return Corner;
    for (const QRectF &r : w)
        if (r.contains(pos))
            return None;
    const QRectF s = screenRect();
    if (!s.contains(pos))
        return None;
    // Between the windows is the inner gap; anywhere else on the screen is the outer one.
    const QRectF between = QRectF(QPointF(w[0].right(), w[1].top()), QPointF(w[1].left(), w[2].bottom()))
                               .united(QRectF(QPointF(w[1].left(), w[1].bottom()), QPointF(w[2].right(), w[2].top())))
                               .adjusted(-4, -4, 4, 4);
    if (between.contains(pos))
        return Inner;
    return Outer;
}

void Stage::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF s = screenRect();
    const qreal k = scale();
    const qreal glow = m_glow.value();

    st.shadow(p, s, qMax<qreal>(3, st.radius() * 0.6), 0.35);
    QLinearGradient wall(s.topLeft(), s.bottomRight());
    wall.setColorAt(0, Style::mix(st.ground(), st.spectrum(5), 0.35));
    wall.setColorAt(0.5, Style::mix(st.ground(), st.spectrum(4), 0.3));
    wall.setColorAt(1, Style::mix(st.ground(), st.spectrum(0), 0.35));
    p.setPen(Qt::NoPen);
    p.setBrush(wall);
    p.drawRoundedRect(s, qMax<qreal>(3, st.radius() * 0.6), qMax<qreal>(3, st.radius() * 0.6));

    // The bar.
    p.setBrush(Style::alpha(st.ground(), 0.85));
    p.drawRect(QRectF(s.left(), s.top(), s.width(), 30 * k));

    const QList<QRectF> w = windowRects();
    const Part lit = m_dragPart != None ? m_dragPart : m_hoverPart;

    // The gaps, tinted when they're the thing being pointed at.
    if (lit == Outer || lit == Inner) {
        QPainterPath gaps;
        gaps.addRect(lit == Outer ? s.adjusted(0, 30 * k, 0, 0) : QRectF(w[0].topRight(), w[2].bottomRight()));
        for (const QRectF &r : w)
            gaps.addRect(r);
        gaps.setFillRule(Qt::OddEvenFill);
        p.setBrush(Style::alpha(st.accent(), 0.16 + 0.22 * glow));
        p.drawPath(gaps);
    }

    const qreal rr = m_roundShown.value() * k * kZoom;
    const qreal border = qMax<qreal>(m_borderShown.value() > 0 ? 1 : 0, m_borderShown.value() * k * 1.6);
    for (int i = 0; i < w.size(); ++i) {
        const QRectF r = w[i];
        p.setPen(Qt::NoPen);
        p.setBrush(Style::mix(st.ground(), st.paperHi(), 0.6));
        p.drawRoundedRect(r, rr, rr);
        // Lines of make-believe content.
        p.setBrush(st.line());
        const qreal lh = qMax<qreal>(2, r.height() * 0.035);
        for (int l = 0; l < 6 && r.top() + 14 + l * lh * 2.4 < r.bottom() - 6; ++l)
            p.drawRoundedRect(QRectF(r.left() + 10, r.top() + 12 + l * lh * 2.4, r.width() * (l % 3 == 0 ? 0.5 : 0.75) - 12, lh),
                              lh / 2, lh / 2);
        if (border > 0) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(i == 0 ? st.accent() : Style::alpha(st.ink(), 0.25), border));
            p.drawRoundedRect(r.adjusted(border / 2, border / 2, -border / 2, -border / 2), qMax<qreal>(0, rr - border / 2),
                              qMax<qreal>(0, rr - border / 2));
        }
    }

    // The rounding handle.
    const QPointF h = cornerHandle();
    const qreal hs = 5 + 2 * (lit == Corner ? 1 : 0) * (0.5 + glow);
    p.setPen(QPen(st.onAccent(), 1.5));
    p.setBrush(st.accent());
    p.drawEllipse(h, hs, hs);

    // The caption: what's pointed at and how big it is.
    QString caption;
    if (lit == Inner)
        caption = tr("Gaps between windows · %1 px").arg(m_in);
    else if (lit == Outer)
        caption = tr("Gaps at the screen edge · %1 px").arg(m_out);
    else if (lit == Corner)
        caption = tr("Window corners · %1 px").arg(m_round);
    else
        caption = tr("Drag the gaps or the corner handle");
    p.setFont(st.font(12, lit != None ? QFont::DemiBold : QFont::Normal));
    p.setPen(lit != None ? st.ink() : st.inkFaint());
    p.drawText(QRectF(s.left(), s.bottom() + 6, s.width(), 22), Qt::AlignCenter, caption);
}

void Stage::mousePressEvent(QMouseEvent *event) {
    m_dragPart = partAt(event->position());
    if (m_dragPart == None)
        return;
    m_grab = event->position();
    m_grabValue = m_dragPart == Inner ? m_in : m_dragPart == Outer ? m_out : m_round;
    // Which way the gutter runs decides which way dragging it moves.
    const QList<QRectF> w = windowRects();
    m_vertical = m_dragPart == Inner ? qAbs(event->position().x() - (w[0].right() + w[1].left()) / 2) < 12
                                     : false;
    m_glow.setTarget(1);
    m_press.setTarget(1);
}

void Stage::mouseMoveEvent(QMouseEvent *event) {
    const QPointF pos = event->position();
    if (m_dragPart == None) {
        const Part part = partAt(pos);
        if (part != m_hoverPart) {
            m_hoverPart = part;
            m_glow.setTarget(part != None ? 0.5 : 0);
            setCursor(part == Corner ? Qt::SizeFDiagCursor : part == Inner ? Qt::SplitHCursor
                      : part == Outer  ? Qt::SizeAllCursor
                                       : Qt::ArrowCursor);
            update();
        }
        return;
    }
    const qreal k = scale();
    const QPointF d = pos - m_grab;
    if (m_dragPart == Inner) {
        // The gutter is symmetric: pulling away from its middle, either way,
        // widens it, and pushing back toward the middle narrows it.
        const QList<QRectF> w = windowRects();
        const qreal middle = m_vertical ? (w[0].right() + w[1].left()) / 2 : (w[1].bottom() + w[2].top()) / 2;
        const qreal from = qAbs((m_vertical ? m_grab.x() : m_grab.y()) - middle);
        const qreal now = qAbs((m_vertical ? pos.x() : pos.y()) - middle);
        const int v = qBound(0, int(qRound(m_grabValue + (now - from) / (k * kZoom))), 40);
        if (v != m_in) {
            setGapsIn(v);
            emit gapsInChanged(v);
        }
    } else if (m_dragPart == Outer) {
        // Toward the middle of the screen is wider.
        const QPointF toCentre = screenRect().center() - m_grab;
        const qreal len = QLineF(QPointF(), toCentre).length();
        const qreal inward = len > 0 ? (d.x() * toCentre.x() + d.y() * toCentre.y()) / len : 0;
        const int v = qBound(0, int(qRound(m_grabValue + inward / (k * kZoom))), 60);
        if (v != m_out) {
            setGapsOut(v);
            emit gapsOutChanged(v);
        }
    } else if (m_dragPart == Corner) {
        const int v = qBound(0, int(qRound(m_grabValue + (d.x() + d.y()) / 2 / (k * kZoom) / 1.2)), 30);
        if (v != m_round) {
            setRounding(v);
            emit roundingChanged(v);
        }
    }
}

void Stage::mouseReleaseEvent(QMouseEvent *) {
    if (m_dragPart != None && m_dragPart != Corner)
        Burst::from(this, mapFromGlobal(QCursor::pos()));
    m_dragPart = None;
    m_press.setTarget(0);
    m_glow.setTarget(m_hoverPart != None ? 0.5 : 0);
    update();
}

void Stage::leaveEvent(QEvent *event) {
    Tactile::leaveEvent(event);
    if (m_dragPart == None) {
        m_hoverPart = None;
        m_glow.setTarget(0);
        update();
    }
}

GlassPreview::GlassPreview(QWidget *parent) : Tactile(parent) {
    follow(&m_px);
    follow(&m_py);
    m_px.snap(0.5);
    m_py.snap(0.5);
    setMinimumSize(320, 180);
    setCursor(Qt::OpenHandCursor);
    setFocusPolicy(Qt::NoFocus);
}

void GlassPreview::setGlass(bool enabled, const QString &style, int blur, int opacity) {
    m_enabled = enabled;
    m_style = style;
    m_blur = blur;
    m_opacity = opacity;
    update();
}

void GlassPreview::resizeEvent(QResizeEvent *event) {
    Tactile::resizeEvent(event);
    m_back = QImage();
    m_blurredRadius = -1;
}

QImage GlassPreview::backdrop() const {
    if (!m_back.isNull() && m_back.size() == size() * devicePixelRatioF())
        return m_back;
    // Soft blobs of the Prism's colours behind a window's worth of lines.
    const Style &st = Style::get();
    const qreal dpr = devicePixelRatioF();
    QImage img(size() * dpr, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(Style::mix(st.ground(), st.ink(), 0.05));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    const QPointF spots[] = {{0.15, 0.3}, {0.4, 0.75}, {0.62, 0.25}, {0.85, 0.65}, {0.3, 0.1}, {0.95, 0.15}};
    for (int i = 0; i < 6; ++i) {
        const QPointF c(spots[i].x() * width(), spots[i].y() * height());
        const qreal r = height() * (0.32 + 0.08 * (i % 3));
        QRadialGradient g(c, r);
        g.setColorAt(0, Style::alpha(st.spectrum(i), 0.95));
        g.setColorAt(1, Style::alpha(st.spectrum(i), 0));
        p.setBrush(g);
        p.drawEllipse(c, r, r);
    }
    p.setPen(QPen(Style::alpha(st.ink(), 0.55), 3, Qt::SolidLine, Qt::RoundCap));
    for (int l = 0; l < 9; ++l) {
        const qreal y = height() * 0.14 + l * height() * 0.085;
        p.drawLine(QPointF(width() * 0.08, y), QPointF(width() * (0.4 + 0.5 * ((l * 37) % 10) / 10.0), y));
    }
    p.end();
    m_back = img;
    return m_back;
}

QImage GlassPreview::blurred(const QImage &source, int radius) {
    QImage img = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (radius <= 0)
        return img;
    const int w = img.width(), h = img.height();
    QList<quint32> line(qMax(w, h));
    for (int pass = 0; pass < 3; ++pass) {
        for (int dir = 0; dir < 2; ++dir) {
            const int len = dir == 0 ? w : h, count = dir == 0 ? h : w;
            for (int j = 0; j < count; ++j) {
                auto px = [&](int i) -> quint32 & {
                    return dir == 0 ? reinterpret_cast<quint32 *>(img.scanLine(j))[i]
                                    : reinterpret_cast<quint32 *>(img.scanLine(i))[j];
                };
                for (int i = 0; i < len; ++i)
                    line[i] = px(i);
                int sum[4] = {0, 0, 0, 0};
                const auto add = [&](quint32 c, int sign) {
                    for (int ch = 0; ch < 4; ++ch)
                        sum[ch] += sign * int((c >> (ch * 8)) & 0xff);
                };
                const int win = 2 * radius + 1;
                for (int i = -radius; i <= radius; ++i)
                    add(line[qBound(0, i, len - 1)], 1);
                for (int i = 0; i < len; ++i) {
                    quint32 out = 0;
                    for (int ch = 0; ch < 4; ++ch)
                        out |= quint32(sum[ch] / win) << (ch * 8);
                    px(i) = out;
                    add(line[qBound(0, i - radius, len - 1)], -1);
                    add(line[qBound(0, i + radius + 1, len - 1)], 1);
                }
            }
        }
    }
    return img;
}

QRectF GlassPreview::pane() const {
    const qreal w = width() * 0.46, h = height() * 0.56;
    const QPointF c(m_px.value() * width(), m_py.value() * height());
    return QRectF(c.x() - w / 2, c.y() - h / 2, w, h);
}

void GlassPreview::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const qreal rad = qMax<qreal>(6, st.radius());
    QPainterPath frame;
    frame.addRoundedRect(QRectF(rect()), rad, rad);
    p.setClipPath(frame);

    const QImage back = backdrop();
    p.drawImage(QRectF(rect()), back);

    const QRectF g = pane();
    QPainterPath glass;
    glass.addRoundedRect(g, rad + 4, rad + 4);
    st.shadow(p, g, rad + 4, 0.25 + 0.5 * m_press.value());

    p.save();
    p.setClipPath(glass, Qt::IntersectClip);
    if (!m_enabled) {
        p.fillRect(g, st.paper());
    } else {
        // Blur scales with how big the preview is drawn, so the dial reads true.
        const int radius = m_style == "clear" ? 0 : qMax(0, int(m_blur * 0.6 * devicePixelRatioF()));
        if (radius != m_blurredRadius) {
            m_blurred = blurred(back, radius);
            m_blurred.setDevicePixelRatio(back.devicePixelRatio());
            m_blurredRadius = radius;
        }
        if (m_style == "liquid") {
            // Liquid glass bends the light: magnify what's behind it a little,
            // more toward the rim.
            const qreal zoom = 1.08;
            const QPointF c = g.center();
            p.save();
            p.translate(c);
            p.scale(zoom, zoom);
            p.translate(-c);
            p.drawImage(QRectF(rect()), m_blurred);
            p.restore();
        } else {
            p.drawImage(QRectF(rect()), m_blurred);
        }
        p.fillRect(g, Style::alpha(st.ground(), (m_opacity - 40) / 60.0 * 0.75));
        if (m_style == "liquid") {
            // A lit rim and a caustic glint.
            QRadialGradient glint(g.topLeft() + QPointF(g.width() * 0.3, g.height() * 0.15), g.width() * 0.6);
            glint.setColorAt(0, QColor(255, 255, 255, 60));
            glint.setColorAt(1, QColor(255, 255, 255, 0));
            p.fillRect(g, glint);
        }
    }
    // A pane's worth of text, so the clarity setting has something to read.
    p.setPen(st.ink());
    p.setFont(st.font(15, QFont::DemiBold));
    p.drawText(g.adjusted(18, 14, -18, -14), Qt::AlignLeft | Qt::AlignTop, tr("Glass"));
    p.setPen(st.inkSoft());
    p.setFont(st.font(12));
    p.drawText(g.adjusted(18, 40, -18, -14), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
               tr("Drag me around. Text on glass should always stay easy to read."));
    p.restore();

    QLinearGradient rim(g.topLeft(), g.bottomRight());
    const qreal edge = m_style == "liquid" ? 0.85 : m_style == "clear" ? 0.35 : 0.5;
    rim.setColorAt(0, QColor(255, 255, 255, int(255 * edge)));
    rim.setColorAt(0.5, QColor(255, 255, 255, int(40 * edge)));
    rim.setColorAt(1, QColor(255, 255, 255, int(160 * edge)));
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QBrush(rim), m_style == "liquid" ? 1.8 : 1));
    p.drawPath(glass);
}

void GlassPreview::mousePressEvent(QMouseEvent *event) {
    if (!pane().contains(event->position()))
        return;
    m_dragging = true;
    m_grab = event->position() - pane().center();
    m_press.setTarget(1);
    setCursor(Qt::ClosedHandCursor);
}

void GlassPreview::mouseMoveEvent(QMouseEvent *event) {
    if (!m_dragging)
        return;
    const QPointF c = event->position() - m_grab;
    m_px.setTarget(qBound(0.2, c.x() / width(), 0.8));
    m_py.setTarget(qBound(0.25, c.y() / height(), 0.75));
}

void GlassPreview::mouseReleaseEvent(QMouseEvent *) {
    m_dragging = false;
    m_press.setTarget(0);
    setCursor(Qt::OpenHandCursor);
}
