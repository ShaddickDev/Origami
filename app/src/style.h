#pragma once

#include <QColor>
#include <QFont>
#include <QObject>
#include <QPainterPath>
#include <QRectF>

class QPainter;
class Settings;
class Theme;

// How much things move. Full: springs with a little overshoot and paper
// bursts. Reduced: quick, no overshoot, no bursts. Off: everything jumps.
enum class Motion { Full, Reduced, Off };

// The design tokens, all derived from the live Omarchy theme: paper surfaces
// a little lighter (or darker, on a light theme) than the ground, ink in three
// strengths, the accent, and a six-colour spectrum from the theme's named
// colours for the Prism flourishes.
class Style : public QObject {
    Q_OBJECT

public:
    static Style &get();
    // Called once by the app (and by tests); until then a fallback palette.
    void install(Theme *theme, Settings *settings);
    void setGlassModuleEnabled(bool enabled);

    QColor ground() const;
    QColor windowGround() const;
    QColor sidebarGround() const;
    QColor cardSurface() const;
    QColor cardBorder() const;
    QColor paper() const;
    QColor paperHi() const;
    QColor ink() const;
    QColor inkSoft() const;
    QColor inkFaint() const;
    QColor line() const;
    QColor accent() const;
    QColor onAccent() const;
    QColor danger() const;
    QColor spectrum(int i) const;
    bool light() const;

    bool glassActive() const;
    QString glassStyle() const;
    int glassOpacity() const;
    int glassTint() const;
    int glassHighlights() const;

    // Hyprland's rounding, so corners match the windows; small things cap at 4.
    qreal radius() const;
    qreal smallRadius() const;

    Motion motion() const;
    bool bursts() const;

    QFont font(qreal pixelSize, int weight = QFont::Normal) const;
    static QColor mix(const QColor &a, const QColor &b, qreal t);
    static QColor alpha(QColor c, qreal a);

    // A soft shadow under a paper shape, deeper as it lifts (0..1).
    void shadow(QPainter &p, const QRectF &rect, qreal radius, qreal lift) const;
    void focusRing(QPainter &p, const QRectF &rect, qreal radius) const;
    // The Prism's light: a white beam into a glass prism, fanning out into
    // the spectrum. What glass previews show through, instead of a desktop.
    void prismLight(QPainter &p, const QRectF &area) const;

signals:
    void changed();

private:
    QColor named(const QString &key, const QColor &fallback) const;

    Theme *m_theme = nullptr;
    Settings *m_settings = nullptr;
    bool m_glassModuleEnabled = true;
};
