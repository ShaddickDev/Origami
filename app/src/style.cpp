#include "style.h"

#include <QApplication>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>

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
    m_glassModuleEnabled = true;
    if (theme)
        connect(theme, &Theme::changed, this, &Style::changed);
    if (settings)
        connect(settings, &Settings::changed, this, [this](const QString &key) {
            if (key.startsWith("interface.") || key == "glass.enabled" || key == "glass.style")
                emit changed();
        });
    emit changed();
}

void Style::setGlassModuleEnabled(bool enabled) {
    if (m_glassModuleEnabled == enabled)
        return;
    m_glassModuleEnabled = enabled;
    emit changed();
}

bool Style::glassActive() const {
    return m_glassModuleEnabled && m_settings && m_settings->boolValue("glass.enabled");
}

QString Style::glassStyle() const {
    return m_settings ? m_settings->text("glass.style") : QStringLiteral("frosted");
}

int Style::glassOpacity() const {
    return m_settings ? m_settings->intValue("glass.opacity") : 86;
}

int Style::glassTint() const {
    return m_settings ? m_settings->intValue("glass.tint") : 28;
}

int Style::glassHighlights() const {
    return m_settings ? m_settings->intValue("glass.highlights") : 60;
}

namespace {
qreal linearChannel(qreal c) {
    return c <= 0.04045 ? c / 12.92 : qPow((c + 0.055) / 1.055, 2.4);
}
qreal relLuminance(const QColor &c) {
    const QColor rgb = c.toRgb();
    return 0.2126 * linearChannel(rgb.redF()) + 0.7152 * linearChannel(rgb.greenF()) + 0.0722 * linearChannel(rgb.blueF());
}
qreal contrastRatio(const QColor &a, const QColor &b) {
    const qreal la = relLuminance(a);
    const qreal lb = relLuminance(b);
    return (qMax(la, lb) + 0.05) / (qMin(la, lb) + 0.05);
}
QColor ensureReadable(const QColor &fg, const QColor &bg, qreal minRatio) {
    if (contrastRatio(fg, bg) >= minRatio)
        return fg;
    const QColor darkTarget(QStringLiteral("#0d1017"));
    const QColor lightTarget(QStringLiteral("#f8fafc"));
    const QColor target = contrastRatio(darkTarget, bg) >= contrastRatio(lightTarget, bg) ? darkTarget : lightTarget;
    for (int step = 1; step <= 10; ++step) {
        const QColor cand = Style::mix(fg, target, step / 10.0);
        if (contrastRatio(cand, bg) >= minRatio)
            return cand;
    }
    return target;
}
} // namespace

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

bool Style::light() const {
    if (!m_theme)
        return false;
    return m_theme->light() || relLuminance(ground()) > 0.42;
}
QColor Style::ground() const { return m_theme ? m_theme->background() : QColor("#0e0e10"); }

QColor Style::windowGround() const {
    const QColor base = ground();
    if (!glassActive())
        return base;
    const QString st = glassStyle();
    const qreal op = qBound<qreal>(0.40, glassOpacity() / 100.0, 1.0);
    const qreal tint = qBound<qreal>(0.0, glassTint() / 100.0, 1.0);
    if (st == "liquid") {
        const QColor tinted = mix(base, light() ? QColor(248, 250, 252) : QColor(12, 16, 24), 0.10 + 0.24 * tint);
        const qreal a = qBound<qreal>(0.46, op * 0.86 + tint * 0.14, 0.96);
        return alpha(tinted, a);
    }
    if (st == "clear") {
        return alpha(base, qBound<qreal>(0.40, op * 0.92, 0.98));
    }
    return alpha(base, op);
}

QColor Style::sidebarGround() const {
    const QColor base = mix(ground(), Qt::black, light() ? 0.03 : 0.18);
    if (!glassActive())
        return base;
    const qreal winA = windowGround().alphaF();
    return alpha(base, qBound<qreal>(0.48, winA + 0.06, 0.98));
}

QColor Style::cardSurface() const {
    const QColor p = paper();
    if (!glassActive())
        return p;
    const QString st = glassStyle();
    const qreal op = qBound<qreal>(0.40, glassOpacity() / 100.0, 1.0);
    const qreal tint = qBound<qreal>(0.0, glassTint() / 100.0, 1.0);
    if (st == "liquid") {
        const QColor lift = mix(p, light() ? Qt::white : ink(), light() ? 0.20 : 0.04);
        return alpha(lift, qBound<qreal>(0.42, op * 0.68 + tint * 0.18, 0.92));
    }
    if (st == "clear")
        return alpha(p, qBound<qreal>(0.46, op * 0.78, 0.94));
    return alpha(p, qBound<qreal>(0.50, op * 0.82, 0.95));
}

QColor Style::cardBorder() const {
    if (!glassActive())
        return line();
    const QString st = glassStyle();
    if (st == "liquid") {
        const qreal shine = qBound<qreal>(0.0, glassHighlights() / 100.0, 1.0);
        return alpha(light() ? QColor(255, 255, 255) : mix(ink(), Qt::white, 0.55), 0.12 + 0.18 * shine);
    }
    return alpha(ink(), light() ? 0.18 : 0.16);
}
QColor Style::ink() const {
    const QColor bg = ground();
    const QColor raw = m_theme ? m_theme->foreground() : QColor("#e6e6e9");
    const bool glass = m_settings && m_settings->boolValue("glass.enabled");
    const bool translucent = glass && (m_settings->text("glass.style") != "frosted" || m_settings->intValue("glass.opacity") < 94);
    // Guarantee WCAG AA/AAA readability in glass, light, and dark modes.
    return ensureReadable(raw, bg, translucent ? 7.2 : 5.5);
}
QColor Style::accent() const { return m_theme ? m_theme->accent() : QColor("#FFD60A"); }
QColor Style::onAccent() const {
    const QColor acc = accent();
    const QColor raw = m_theme ? m_theme->accentForeground() : QColor("#000000");
    return ensureReadable(raw, acc, 4.6);
}
QColor Style::paper() const {
    const bool glass = m_settings && m_settings->boolValue("glass.enabled");
    return mix(ground(), ink(), light() ? (glass ? 0.065 : 0.045) : (glass ? 0.085 : 0.06));
}
QColor Style::paperHi() const {
    const bool glass = m_settings && m_settings->boolValue("glass.enabled");
    return mix(ground(), ink(), light() ? (glass ? 0.12 : 0.09) : (glass ? 0.15 : 0.12));
}
QColor Style::inkSoft() const {
    const bool glass = m_settings && m_settings->boolValue("glass.enabled");
    const bool clearOrLiquid = glass && m_settings->text("glass.style") != "frosted";
    return alpha(ink(), clearOrLiquid ? 0.88 : (glass ? 0.80 : 0.72));
}
QColor Style::inkFaint() const {
    const bool glass = m_settings && m_settings->boolValue("glass.enabled");
    const bool clearOrLiquid = glass && m_settings->text("glass.style") != "frosted";
    return alpha(ink(), clearOrLiquid ? 0.70 : (glass ? 0.58 : 0.46));
}
QColor Style::line() const { return alpha(ink(), light() ? 0.16 : 0.13); }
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
