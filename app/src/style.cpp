#include "style.h"

#include <QApplication>
#include <QPainter>
#include <QPainterPath>

#include "settings.h"
#include "theme.h"

Style &Style::get() {
    static Style style;
    return style;
}

void Style::install(Theme *theme, Settings *settings) {
    if (m_theme)
        disconnect(m_theme, nullptr, this, nullptr);
    if (m_settings)
        disconnect(m_settings, nullptr, this, nullptr);
    m_theme = theme;
    m_settings = settings;
    if (theme)
        connect(theme, &Theme::changed, this, &Style::changed);
    if (settings)
        connect(settings, &Settings::changed, this, [this](const QString &key) {
            if (key.startsWith("interface."))
                emit changed();
        });
    emit changed();
}

QColor Style::named(const QString &key, const QColor &fallback) const {
    if (!m_theme)
        return fallback;
    const QVariant value = m_theme->colors().value(key);
    const QColor c = value.value<QColor>();
    return c.isValid() ? c : fallback;
}

QColor Style::mix(const QColor &a, const QColor &b, qreal t) {
    const QColor x = a.toRgb(), y = b.toRgb();
    return QColor::fromRgbF(x.redF() + (y.redF() - x.redF()) * t, x.greenF() + (y.greenF() - x.greenF()) * t,
                            x.blueF() + (y.blueF() - x.blueF()) * t, x.alphaF() + (y.alphaF() - x.alphaF()) * t);
}

QColor Style::alpha(QColor c, qreal a) {
    c.setAlphaF(c.alphaF() * a);
    return c;
}

bool Style::light() const { return m_theme && m_theme->light(); }
QColor Style::ground() const { return m_theme ? m_theme->background() : QColor("#0e0e10"); }
QColor Style::ink() const { return m_theme ? m_theme->foreground() : QColor("#e6e6e9"); }
QColor Style::accent() const { return m_theme ? m_theme->accent() : QColor("#FFD60A"); }
QColor Style::onAccent() const { return m_theme ? m_theme->accentForeground() : QColor("#000000"); }
QColor Style::paper() const { return mix(ground(), ink(), light() ? 0.045 : 0.06); }
QColor Style::paperHi() const { return mix(ground(), ink(), light() ? 0.09 : 0.12); }
QColor Style::inkSoft() const { return alpha(ink(), 0.68); }
QColor Style::inkFaint() const { return alpha(ink(), 0.42); }
QColor Style::line() const { return alpha(ink(), light() ? 0.14 : 0.11); }
QColor Style::danger() const { return named("red", QColor("#e5534b")); }

QColor Style::spectrum(int i) const {
    // The Prism's six faces, from the theme where it names them.
    static const char *keys[] = {"red", "orange", "yellow", "green", "blue", "magenta"};
    static const int hues[] = {0, 30, 55, 140, 215, 290};
    const int k = ((i % 6) + 6) % 6;
    return named(keys[k], QColor::fromHsv(hues[k], 150, 235));
}

qreal Style::radius() const { return m_theme ? m_theme->radius() : 0; }
qreal Style::smallRadius() const { return qMin<qreal>(4, radius()); }

Motion Style::motion() const {
    const QString m = m_settings ? m_settings->text("interface.motion") : QString("full");
    if (m == "off")
        return Motion::Off;
    if (m == "reduced")
        return Motion::Reduced;
    return Motion::Full;
}

bool Style::bursts() const {
    return motion() == Motion::Full && (!m_settings || m_settings->boolValue("interface.bursts"));
}

QFont Style::font(qreal pixelSize, int weight) const {
    QFont f = QApplication::font();
    f.setPixelSize(qRound(pixelSize));
    f.setWeight(QFont::Weight(weight));
    return f;
}

void Style::shadow(QPainter &p, const QRectF &rect, qreal radius, qreal lift) const {
    // Layered translucent shapes stand in for a blur: cheap, and soft enough.
    p.save();
    p.setPen(Qt::NoPen);
    const QColor base = light() ? QColor(40, 30, 20) : QColor(0, 0, 0);
    const int layers = 6;
    for (int i = layers; i >= 1; --i) {
        const qreal spread = (1.5 + lift * 7) * i / layers;
        QColor c = base;
        c.setAlphaF((light() ? 0.035 : 0.07) * (0.6 + lift));
        p.setBrush(c);
        p.drawRoundedRect(rect.adjusted(-spread, -spread * 0.4, spread, spread * 1.3).translated(0, 1 + lift * 4),
                          radius + spread, radius + spread);
    }
    p.restore();
}

void Style::focusRing(QPainter &p, const QRectF &rect, qreal radius) const {
    p.save();
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(accent(), 2));
    p.drawRoundedRect(rect.adjusted(-3, -3, 3, 3), radius + 3, radius + 3);
    p.restore();
}

void Style::prismLight(QPainter &p, const QRectF &a) const {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.setClipRect(a);
    const qreal h = a.height();
    // The prism: an upright triangle a little left of centre.
    const QPointF apex(a.left() + a.width() * 0.36, a.top() + h * 0.16);
    const QPointF baseL(apex.x() - h * 0.36, a.top() + h * 0.84), baseR(apex.x() + h * 0.36, a.top() + h * 0.84);
    // The white beam, entering from the left.
    const QPointF in(a.left(), a.top() + h * 0.62);
    const QPointF hitL((apex.x() + baseL.x()) / 2, (apex.y() + baseL.y()) / 2);
    const QPointF hitR((apex.x() + baseR.x()) / 2 + h * 0.02, (apex.y() + baseR.y()) / 2 - h * 0.02);
    QLinearGradient beam(in, hitL);
    beam.setColorAt(0, QColor(255, 255, 255, 40));
    beam.setColorAt(1, QColor(255, 255, 255, 230));
    p.setPen(QPen(QBrush(beam), qMax<qreal>(2, h * 0.025), Qt::SolidLine, Qt::RoundCap));
    p.drawLine(in, hitL);
    p.setPen(QPen(QColor(255, 255, 255, 120), qMax<qreal>(1.5, h * 0.015)));
    p.drawLine(hitL, hitR);
    // The spectrum, fanning out to the right edge.
    p.setPen(Qt::NoPen);
    const int bands = 6;
    const qreal spread = h * 0.75, top = hitR.y() - spread * 0.25;
    for (int i = 0; i < bands; ++i) {
        const qreal y0 = top + spread * i / bands, y1 = top + spread * (i + 1) / bands;
        QPainterPath band;
        band.moveTo(hitR);
        band.lineTo(a.right() + 2, y0);
        band.lineTo(a.right() + 2, y1);
        band.closeSubpath();
        QLinearGradient g(hitR, QPointF(a.right(), hitR.y()));
        g.setColorAt(0, Style::alpha(spectrum(i), 0.35));
        g.setColorAt(1, Style::alpha(spectrum(i), 0.95));
        p.setBrush(g);
        p.drawPath(band);
    }
    // The glass of the prism, over the beam where it passes through.
    QPainterPath prism;
    prism.addPolygon(QPolygonF({apex, baseR, baseL}));
    prism.closeSubpath();
    QLinearGradient glass(apex, QPointF(apex.x(), baseL.y()));
    glass.setColorAt(0, QColor(255, 255, 255, 60));
    glass.setColorAt(1, QColor(255, 255, 255, 18));
    p.setBrush(glass);
    p.setPen(QPen(QColor(255, 255, 255, 200), qMax<qreal>(1, h * 0.012), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(prism);
    p.restore();
}
