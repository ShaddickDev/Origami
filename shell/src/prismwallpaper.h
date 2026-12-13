#pragma once

#include <QList>
#include <QString>
#include <QVector2D>
#include <QVector3D>
#include <array>

// Origami Prism: ported from Omagami Prism and upgraded with Origami Liquid
// optical lighting effects (dynamic dispersion, dual-lobe specular catchlights,
// caustic rim glow, and the Liquid Glass studio light).
//
//   origami-prism --wallpaper                 run live behind windows on every screen
//   origami-prism --wallpaper-any             run regardless of the active theme
//   origami-prism --wallpaper-render <light> <out.png> [width height yaw pitch time]
//                                             render a high-resolution still
//   origami-prism --mark-render [dir]         render turntable sheets, one per light
namespace PrismScene {

constexpr float kCameraZ = 6.0f;
constexpr float kFocal = 2.6f;
constexpr float kWorldPerScreen = kCameraZ / kFocal;

enum Light { DarkSide = 0, Studio, Aurora, Ember, Neon, Liquid, LightCount };
QString lightName(int light);
int lightForBackground(const QString &path);

struct Plane {
    QVector3D normal; // outward
    float offset;
};
const QList<Plane> &planes();
const QList<QVector3D> &sparkCorners();

using Rotation = std::array<float, 9>; // row-major
Rotation rotation(float yaw, float pitch);
QVector3D rotate(const Rotation &r, const QVector3D &v);
QVector3D rotateBack(const Rotation &r, const QVector3D &v);
QVector2D project(const QVector3D &world);

QVector2D stoneCentre();
QVector2D beamSource(float aspect);

bool hitStone(const QVector3D &origin, const QVector3D &direction, float *tIn = nullptr, int *faceIn = nullptr);
bool coversPoint(const Rotation &r, const QVector2D &screen);

struct BeamPath {
    bool hit = false;
    QVector2D entry;
    QVector2D exit;
    QVector2D fanRed;
    QVector2D fanViolet;
};
BeamPath traceBeam(const Rotation &r, float aspect);

} // namespace PrismScene

constexpr int kMarkFrames = 720;
constexpr int kMarkColumns = 36;
constexpr int kMarkSize = 64;

int runPrismWallpaper(int argc, char **argv);
int renderPrismMarks(int argc, char **argv);
int renderPrismStill(int argc, char **argv);
