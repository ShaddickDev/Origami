#include "stage.h"
#include "home.h"
#include <QFileInfo>
#include <QStandardPaths>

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

    // No desktop: just where the screen's edge is, for the edge gaps.
    p.setPen(QPen(Style::alpha(st.ink(), 0.3), 1, Qt::DashLine));
    p.setBrush(Qt::NoBrush);
    p.drawRect(s.adjusted(0, 30 * k, 0, 0));
    p.setPen(Qt::NoPen);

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
        caption = tr("Gaps between frames · %1 px").arg(m_in);
    else if (lit == Outer)
        caption = tr("Gaps at the screen edge · %1 px").arg(m_out);
    else if (lit == Corner)
        caption = tr("Frame corners · %1 px").arg(m_round);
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
    connect(&Thumbs::get(), &Thumbs::loaded, this, [this](const QString &path) {
        if (path == m_wallpaper) {
            m_back = {};
            m_blurredRadius = -1;
            update();
        }
    });
    follow(&m_px);
    follow(&m_py);
    m_px.snap(0.5);
    m_py.snap(0.5);
    setMinimumSize(320, 180);
    setCursor(Qt::OpenHandCursor);
    setFocusPolicy(Qt::NoFocus);
    connect(&Style::get(), &Style::changed, this, [this] {
        m_back = QImage();
        m_blurredRadius = -1;
        update();
    });
}

void GlassPreview::setGlass(bool enabled, const QString &style, int blur, int opacity,
                            int bend, int shine, int dispersion, int depth, int tint) {
    m_bend = bend / 100.0;
    m_shine = shine / 100.0;
    m_dispersion = dispersion / 100.0;
    m_depth = qBound(8, depth, 32);
    m_tint = tint / 100.0;
    m_enabled = enabled;
    m_style = style;
    m_blur = blur;
    m_opacity = opacity;
    update();
}

void GlassPreview::showEvent(QShowEvent *event) {
    Tactile::showEvent(event);
    const QFileInfo file(QFileInfo(QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation)
                                    + "/omarchy/current/background").canonicalFilePath());
    QString path = file.filePath();
    if (QStringList{"mp4", "webm", "mkv", "mov"}.contains(file.suffix().toLower()))
        path = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
               + "/origami/moving/" + file.completeBaseName() + ".jpg";
    if (path != m_wallpaper) {
        m_wallpaper = path;
        m_back = {};
        m_blurredRadius = -1;
    }
}

void GlassPreview::resizeEvent(QResizeEvent *event) {
    Tactile::resizeEvent(event);
    m_back = QImage();
    m_blurredRadius = -1;
}

QImage GlassPreview::backdrop() const {
    if (!m_back.isNull() && m_back.size() == size() * devicePixelRatioF())
        return m_back;
    const Style &st = Style::get();
    const qreal dpr = devicePixelRatioF();
    QImage img(size() * dpr, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(Style::mix(st.ground(), st.ink(), 0.05));
    QPainter p(&img);
    const QImage picture = Thumbs::get().image(m_wallpaper);
    if (!picture.isNull()) {
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QSizeF cover = QSizeF(picture.size()).scaled(size(), Qt::KeepAspectRatioByExpanding);
        p.drawImage(QRectF((width()-cover.width())/2, (height()-cover.height())/2,
                           cover.width(), cover.height()), picture);
    } else {
        st.prismLight(p, QRectF(rect()));
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 5; ++i) {
            p.setBrush(Style::alpha(st.spectrum(i), 0.6));
            p.drawEllipse(QPointF(width() * (0.16 + i * 0.17), height() * (i % 2 ? 0.7 : 0.28)),
                          width() * 0.17, width() * 0.17);
        }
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
    const qreal w = width() * 0.60, h = height() * 0.54;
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
        p.drawImage(QRectF(rect()), m_blurred);
        if (m_style == "liquid" && m_bend > 0) {
            // Apple Liquid Glass meniscus: outer bevel magnifies the sharp backdrop
            // while the flat body stays smoothly frosted, with subtle prism dispersion.
            const QPointF c = g.center();
            const int bands = qBound(8, m_depth, 24);
            QPainterPath outer = glass;
            for (int i = 0; i < bands; ++i) {
                const qreal inset = (i + 1.0) * (m_depth / qreal(bands));
                const qreal r = qMax(1.0, rad + 4 - inset);
                QPainterPath inner;
                inner.addRoundedRect(g.adjusted(inset, inset, -inset, -inset), r, r);
                QPainterPath band = outer;
                band.addPath(inner);
                const qreal u = 1.0 - i / qreal(bands); // 1 at rim, 0 at inner join
                const qreal curve = u * u * u;
                const qreal zoom = 1.0 + m_bend * 0.24 * curve;
                p.save();
                p.setClipPath(band, Qt::IntersectClip);
                p.translate(c);
                p.scale(zoom, zoom);
                p.translate(-c);
                p.drawImage(QRectF(rect()), m_blurred);
                // Crisp sharp backdrop shines through the steep meniscus edge
                p.setOpacity(qBound(0.0, 0.72 * u * u, 0.78));
                p.drawImage(QRectF(rect()), back);
                if (m_dispersion > 0.05 && i < 4) {
                    p.setOpacity(0.16 * m_dispersion * u);
                    p.translate(1.2 * m_dispersion, 0.0);
                    p.fillRect(g, QColor(255, 90, 120, 48));
                    p.translate(-2.4 * m_dispersion, 0.0);
                    p.fillRect(g, QColor(80, 170, 255, 48));
                }
                p.restore();
                outer = inner;
            }
        }
        const qreal tintA = m_style == "liquid" ? qBound(0.06, (m_opacity / 100.0) * 0.45 + m_tint * 0.32, 0.85)
                                                : m_opacity / 100.0;
        p.fillRect(g, Style::alpha(st.ground(), tintA));
        if (m_style == "liquid") {
            // Subtle white crystalline tint & dual-corner opposing specular catchlights
            p.fillRect(g, QColor(255, 255, 255, int(14 + 44 * m_tint)));
            QRadialGradient topLeft(g.topLeft() + QPointF(g.width() * 0.14, g.height() * 0.12), g.width() * 0.55);
            topLeft.setColorAt(0, QColor(255, 255, 255, int(105 * m_shine)));
            topLeft.setColorAt(0.45, QColor(255, 255, 255, int(24 * m_shine)));
            topLeft.setColorAt(1, QColor(255, 255, 255, 0));
            p.fillRect(g, topLeft);
            QRadialGradient botRight(g.bottomRight() - QPointF(g.width() * 0.12, g.height() * 0.12), g.width() * 0.42);
            botRight.setColorAt(0, QColor(255, 255, 255, int(52 * m_shine)));
            botRight.setColorAt(1, QColor(255, 255, 255, 0));
            p.fillRect(g, botRight);
        }
    }
    const QRectF content = g.adjusted(16, 12, -16, -12);
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 3; ++i) {
        p.setBrush(st.spectrum(i));
        p.drawEllipse(content.topLeft() + QPointF(4 + 13*i, 5), 4, 4);
    }
    p.setPen(st.ink());
    p.setFont(st.font(17, QFont::DemiBold));
    p.drawText(content.adjusted(0, 19, 0, 0), Qt::AlignLeft | Qt::AlignTop,
               m_style == "liquid" ? tr("Liquid") : m_style == "clear" ? tr("Clear") : tr("Frosted"));
    p.setFont(st.font(12));
    p.drawText(content.adjusted(0, 46, 0, 0), Qt::AlignLeft | Qt::AlignTop, tr("%1% opacity").arg(m_opacity));
    p.restore();

    if (m_style == "liquid") {
        // Outer subtle contrast edge + crisp dual-lobe inner specular rim hairline
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 58), 1.0));
        p.drawPath(glass);
        QPainterPath innerRim;
        innerRim.addRoundedRect(g.adjusted(1.0, 1.0, -1.0, -1.0), rad + 3, rad + 3);
        QLinearGradient rim(g.topLeft(), g.bottomRight());
        const qreal edge = 0.25 + 0.75 * m_shine;
        rim.setColorAt(0.0, QColor(255, 255, 255, int(250 * edge)));
        rim.setColorAt(0.32, QColor(255, 255, 255, int(55 * edge)));
        rim.setColorAt(0.68, QColor(255, 255, 255, int(35 * edge)));
        rim.setColorAt(1.0, QColor(255, 255, 255, int(195 * edge)));
        p.setPen(QPen(QBrush(rim), 1.6));
        p.drawPath(innerRim);
    } else {
        QLinearGradient rim(g.topLeft(), g.bottomRight());
        const qreal edge = m_style == "clear" ? 0.35 : 0.5;
        rim.setColorAt(0, QColor(255, 255, 255, int(255 * edge)));
        rim.setColorAt(0.5, QColor(255, 255, 255, int(40 * edge)));
        rim.setColorAt(1, QColor(255, 255, 255, int(160 * edge)));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QBrush(rim), 1.0));
        p.drawPath(glass);
    }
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
    m_px.setTarget(qBound(0.32, c.x() / width(), 0.68));
    m_py.setTarget(qBound(0.30, c.y() / height(), 0.70));
}

void GlassPreview::mouseReleaseEvent(QMouseEvent *) {
    m_dragging = false;
    m_press.setTarget(0);
    setCursor(Qt::OpenHandCursor);
}
