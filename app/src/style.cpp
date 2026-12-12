#include "style.h"

#include <QApplication>
#include <QPainter>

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
