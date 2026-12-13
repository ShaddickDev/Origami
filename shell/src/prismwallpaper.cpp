#include "prismwallpaper.h"

#include <LayerShellQt/Window>
#include <QCursor>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QLockFile>
#include <QMatrix3x3>
#include <QMouseEvent>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFramebufferObjectFormat>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWindow>
#include <QPointer>
#include <QProcess>
#include <QScreen>
#include <QStandardPaths>
#include <QTimer>
#include <QWheelEvent>
#include <QBuffer>
#include <QColorSpace>
#include <QDateTime>
#include <QRegularExpression>
#include <QCryptographicHash>
#include <QHash>
#include <algorithm>
#include <memory>
#include <cmath>
#include <csignal>
#include <unistd.h>
#include <vector>

namespace PrismScene {

namespace {

// The Prism in the logo's units (y down: table at 4.2, girdle at 12.6, culet at
// 28.8). Six table corners, six girdle corners turned half a step from them,
// one culet: a ring of up and down triangles for the crown, six long
// triangles for the pavilion. Every face a flat triangle.
constexpr int kSides = 6;
constexpr float kScale = 1.0f / 30.0f;
constexpr float kCentreY = 15.5f;

QVector3D logoPoint(float r, float a, float y) {
    return QVector3D(r * std::sin(a), -(y - kCentreY), r * std::cos(a)) * kScale;
}
QVector3D tableCorner(int i) { return logoPoint(8.6f, (i % kSides) * float(M_PI) / 3.0f, 4.2f); }
QVector3D girdleCorner(int i) {
    return logoPoint(13.8f, (i % kSides) * float(M_PI) / 3.0f + float(M_PI) / 6.0f, 12.6f);
}
QVector3D culet() { return logoPoint(0, 0, 28.8f); }

QVector3D refract(const QVector3D &i, const QVector3D &n, float eta) {
    const float cosi = QVector3D::dotProduct(n, i);
    const float k = 1.0f - eta * eta * (1.0f - cosi * cosi);
    if (k < 0.0f)
        return {};
    return eta * i - (eta * cosi + std::sqrt(k)) * n;
}
QVector3D reflect(const QVector3D &i, const QVector3D &n) { return i - 2.0f * QVector3D::dotProduct(n, i) * n; }

} // namespace

QString lightName(int light) {
    static const char *names[] = {"dark-side", "studio", "aurora", "ember", "neon", "liquid"};
    return light >= 0 && light < LightCount ? QString::fromLatin1(names[light]) : QString();
}

int lightForBackground(const QString &path) {
    QString name = QFileInfo(path).completeBaseName().toLower();
    name.remove(' ').remove('_');
    if (name.contains("liquid"))
        return Liquid;
    if (name.contains("darkside") || name.contains("dark-side"))
        return DarkSide;
    for (int light = Studio; light < LightCount; ++light)
        if (name.contains(lightName(light)))
            return light;
    return Liquid;
}

const QList<Plane> &planes() {
    static const QList<Plane> faces = [] {
        const QVector3D centre = logoPoint(0, 0, 15.0f);
        QList<Plane> out;
        auto add = [&](QVector3D a, QVector3D b, QVector3D c) {
            QVector3D n = QVector3D::crossProduct(b - a, c - a).normalized();
            if (QVector3D::dotProduct(n, a - centre) < 0)
                n = -n;
            out.append({n, QVector3D::dotProduct(n, a)});
        };
        add(tableCorner(0), tableCorner(1), tableCorner(2));
        for (int i = 0; i < kSides; ++i) {
            add(tableCorner(i), tableCorner(i + 1), girdleCorner(i));
            add(girdleCorner(i + kSides - 1), girdleCorner(i), tableCorner(i));
            add(girdleCorner(i), girdleCorner(i + 1), culet());
        }
        return out;
    }();
    return faces;
}

const QList<QVector3D> &sparkCorners() {
    static const QList<QVector3D> corners = [] {
        QList<QVector3D> out;
        for (int i = 0; i < kSides; ++i)
            out << girdleCorner(i) << tableCorner(i);
        out << culet();
        return out;
    }();
    return corners;
}

Rotation rotation(float yaw, float pitch) {
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    // Rx(pitch) * Ry(yaw): turn about the upright, then tip the table toward the viewer
    return {cy, 0, sy, sp * sy, cp, -sp * cy, -cp * sy, sp, cp * cy};
}

QVector3D rotate(const Rotation &r, const QVector3D &v) {
    return {r[0] * v.x() + r[1] * v.y() + r[2] * v.z(), r[3] * v.x() + r[4] * v.y() + r[5] * v.z(),
            r[6] * v.x() + r[7] * v.y() + r[8] * v.z()};
}
QVector3D rotateBack(const Rotation &r, const QVector3D &v) {
    return {r[0] * v.x() + r[3] * v.y() + r[6] * v.z(), r[1] * v.x() + r[4] * v.y() + r[7] * v.z(),
            r[2] * v.x() + r[5] * v.y() + r[8] * v.z()};
}

QVector2D project(const QVector3D &p) { return QVector2D(p.x(), p.y()) * (kFocal / (kCameraZ - p.z())); }

// Its middle (halfway from table to culet, with the perspective of the camera)
// in the middle of the screen
QVector2D stoneCentre() { return QVector2D(0.0f, 0.006f); }
QVector2D beamSource(float aspect) { return QVector2D(-aspect * 0.5f * 1.05f, -0.16f); }

static QVector3D stoneWorld() { return QVector3D(stoneCentre() * kWorldPerScreen, 0.0f); }

bool hitStone(const QVector3D &o, const QVector3D &d, float *tInOut, int *faceIn) {
    float tIn = -1e9f, tOut = 1e9f;
    int fIn = -1;
    for (int i = 0; i < planes().size(); ++i) {
        const Plane &p = planes()[i];
        const float den = QVector3D::dotProduct(p.normal, d);
        const float num = p.offset - QVector3D::dotProduct(p.normal, o);
        if (std::abs(den) < 1e-6f) {
            if (num < 0)
                return false;
            continue;
        }
        const float t = num / den;
        if (den < 0) {
            if (t > tIn) {
                tIn = t;
                fIn = i;
            }
        } else {
            tOut = std::min(tOut, t);
        }
    }
    if (!(tIn < tOut && tOut > 0))
        return false;
    if (tInOut)
        *tInOut = tIn;
    if (faceIn)
        *faceIn = fIn;
    return true;
}

bool coversPoint(const Rotation &r, const QVector2D &screen) {
    const QVector3D ro(0, 0, kCameraZ);
    const QVector3D rd = QVector3D(screen.x(), screen.y(), -kFocal).normalized();
    return hitStone(rotateBack(r, ro - stoneWorld()), rotateBack(r, rd));
}

BeamPath traceBeam(const Rotation &r, float aspect) {
    BeamPath path;
    const QVector2D source = beamSource(aspect);
    const QVector2D heart = stoneCentre();
    const QVector3D origin(source * kWorldPerScreen, 0.0f), target(heart * kWorldPerScreen, 0.0f);
    const QVector3D dir = (target - origin).normalized();
    const QVector3D pos = stoneWorld();
    const QVector3D o = rotateBack(r, origin - pos), d = rotateBack(r, dir);

    path.entry = heart;
    path.exit = heart;
    path.fanRed = path.fanViolet = QVector2D(dir.x(), dir.y()).normalized();
    float tIn = 0;
    int face = -1;
    if (!hitStone(o, d, &tIn, &face))
        return path;
    path.hit = true;
    const QVector3D p0 = o + d * tIn;
    path.entry = project(rotate(r, p0) + pos);

    // Red and violet, with the glass's dispersion drawn larger than life
    const float iors[2] = {1.44f, 1.64f};
    QVector2D dirs[2];
    QVector2D exits[2];
    for (int w = 0; w < 2; ++w) {
        const float n = iors[w];
        QVector3D v = refract(d, planes()[face].normal, 1.0f / n);
        QVector3D p = p0;
        QVector3D out;
        for (int bounce = 0; bounce < 12 && !v.isNull(); ++bounce) {
            float tMin = 1e9f;
            int fe = -1;
            for (int i = 0; i < planes().size(); ++i) {
                const float den = QVector3D::dotProduct(planes()[i].normal, v);
                if (den > 1e-5f) {
                    const float t = (planes()[i].offset - QVector3D::dotProduct(planes()[i].normal, p)) / den;
                    if (t > 1e-5f && t < tMin) {
                        tMin = t;
                        fe = i;
                    }
                }
            }
            if (fe < 0)
                break;
            p += v * tMin;
            const QVector3D ne = planes()[fe].normal;
            out = refract(v, -ne, n);
            if (!out.isNull())
                break;
            v = reflect(v, -ne);
        }
        if (out.isNull())
            out = v;
        const QVector3D exitWorld = rotate(r, p) + pos;
        const QVector3D outWorld = rotate(r, out);
        exits[w] = project(exitWorld);
        QVector2D screenDir = project(exitWorld + outWorld * 0.4f) - exits[w];
        if (screenDir.lengthSquared() < 1e-8f)
            screenDir = QVector2D(outWorld.x(), outWorld.y());
        if (screenDir.lengthSquared() < 1e-8f)
            screenDir = QVector2D(1, 0);
        dirs[w] = screenDir.normalized();
    }
    path.exit = exits[0];
    path.fanRed = dirs[0];
    path.fanViolet = dirs[1];
    return path;
}

} // namespace PrismScene

using namespace PrismScene;

namespace {

QString stateCurrent() {
    return qEnvironmentVariable("XDG_STATE_HOME", QDir::homePath() + "/.local/state") + "/omarchy/current";
}

// Omagami's Theme animations setting (Settings, Themes): Full, Boot only or Paused
enum Motion { MotionFull, MotionBootOnly, MotionStill };

QString origamiConfig() {
    return qEnvironmentVariable("XDG_CONFIG_HOME", QDir::homePath() + "/.config") + "/origami";
}

struct LiquidTuning {
    float dispersion = 0.55f;
    float highlights = 0.85f;
    float refraction = 0.65f;
    Motion motion = MotionFull;
};

LiquidTuning readOrigamiSettings() {
    LiquidTuning t;
    QFile file(origamiConfig() + "/settings.json");
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
        if (o.contains("glass.dispersion"))
            t.dispersion = std::clamp(float(o["glass.dispersion"].toDouble(55.0) / 100.0), 0.0f, 1.0f);
        if (o.contains("glass.highlights"))
            t.highlights = std::clamp(float(o["glass.highlights"].toDouble(85.0) / 100.0), 0.0f, 1.0f);
        if (o.contains("glass.refraction"))
            t.refraction = std::clamp(float(o["glass.refraction"].toDouble(65.0) / 100.0), 0.0f, 1.0f);
        const QString m = o["interface.motion"].toString();
        if (m == "off")
            t.motion = MotionStill;
        else if (m == "reduced")
            t.motion = MotionBootOnly;
        else
            t.motion = MotionFull;
    }
    return t;
}

bool themeHasPrismMarker(const QString &current) {
    return QFileInfo::exists(current + "/theme/origami-wallpaper")
           || QFileInfo::exists(current + "/theme/omagami-wallpaper");
}

QString markLightPath() {
    return qEnvironmentVariable("XDG_STATE_HOME", QDir::homePath() + "/.local/state") + "/origami/mark-light";
}

void publishLight(int light) {
    QDir().mkpath(QFileInfo(markLightPath()).absolutePath());
    QSaveFile file(markLightPath());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(lightName(light).toUtf8() + '\n');
        file.commit();
    }
}

struct ShaderInputs {
    Rotation rot;
    float time = 0;
    int lightA = 0, lightB = 0;
    float lightMix = 0;
    BeamPath beam;
    QVector2D fanRed, fanViolet;
    int output = 0;
    float aspect = 16.0f / 9.0f;
    float liquidDispersion = 0.55f;
    float liquidHighlights = 0.85f;
    float liquidRefraction = 0.65f;
};

bool buildProgram(QOpenGLShaderProgram &program) {
    QFile source(":/wallpaper/prism.frag");
    if (!source.open(QIODevice::ReadOnly))
        return false;
    program.addShaderFromSourceCode(QOpenGLShader::Vertex,
                                    "#version 330 core\n"
                                    "void main() { vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);"
                                    " gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }");
    if (!program.addShaderFromSourceCode(QOpenGLShader::Fragment, source.readAll()) || !program.link()) {
        qWarning("Prism wallpaper shader: %s", qPrintable(program.log()));
        return false;
    }
    program.bind();
    program.setUniformValue("uPlaneCount", int(planes().size()));
    for (int i = 0; i < planes().size(); ++i)
        program.setUniformValue(qPrintable(QString("uPlanes[%1]").arg(i)),
                                QVector4D(planes()[i].normal, planes()[i].offset));
    for (int i = 0; i < sparkCorners().size(); ++i)
        program.setUniformValue(qPrintable(QString("uSparks[%1]").arg(i)), sparkCorners()[i]);
    program.setUniformValue("uPos", stoneCentre() * kWorldPerScreen);
    program.setUniformValue("uExposure", 1.0f);
    program.setUniformValue("uMark", 0);
    program.setUniformValue("uLinePx", 1.0f);
    return true;
}

void setFrameUniforms(QOpenGLShaderProgram &program, const QSize &pixels, const ShaderInputs &in) {
    program.setUniformValue("uRes", QVector2D(pixels.width(), pixels.height()));
    program.setUniformValue("uTime", in.time);
    program.setUniformValue("uRot", QMatrix3x3(in.rot.data()));
    program.setUniformValue("uLightA", in.lightA);
    program.setUniformValue("uLightB", in.lightB);
    program.setUniformValue("uLightMix", in.lightMix);
    program.setUniformValue("uSource", beamSource(in.aspect));
    program.setUniformValue("uEntry", in.beam.entry);
    program.setUniformValue("uExit", in.beam.exit);
    program.setUniformValue("uFanA", in.fanRed);
    program.setUniformValue("uFanB", in.fanViolet);
    program.setUniformValue("uBeamHit", in.beam.hit ? 1.0f : 0.0f);
    program.setUniformValue("uOutput", in.output);
    program.setUniformValue("uLiquidDispersion", in.liquidDispersion);
    program.setUniformValue("uLiquidHighlights", in.liquidHighlights);
    program.setUniformValue("uLiquidRefraction", in.liquidRefraction);
}

// The spectrum, steady as in the album: it leaves the stone's right-hand edge
// bent a little below the beam, red above violet. The turning stone only sways
// it and breathes its width, in step with its six facets passing the light.
void steadyFan(float yaw, float aspect, QVector2D &apex, QVector2D &red, QVector2D &violet) {
    const QVector2D heart = stoneCentre();
    const QVector2D beam = (heart - beamSource(aspect)).normalized();
    const float facet = 6.0f * yaw;
    const float mid = std::atan2(beam.y(), beam.x()) - 0.30f + 0.035f * std::sin(facet);
    const float half = 0.062f + 0.010f * std::cos(facet);
    red = QVector2D(std::cos(mid + half), std::sin(mid + half));
    violet = QVector2D(std::cos(mid - half), std::sin(mid - half));
    const QVector2D centre(std::cos(mid), std::sin(mid));
    apex = heart - centre * 0.03f;   // behind the heart, so it has width where it leaves the stone
}

class WallpaperController;

// One screen's wallpaper: a full-screen surface below the windows.
class PrismView : public QOpenGLWindow {
public:
    PrismView(QScreen *screen, WallpaperController *controller, bool hdr);
    ~PrismView() override;

    void setLight(int light);
    void setLightNow(int light) { m_lightA = m_lightB = light; m_lightMix = 0; update(); }
    void setPaused(bool paused);
    void setMotion(Motion motion);
    void setLiquidTuning(const LiquidTuning &t) { m_tuning = t; update(); }
    bool hdr() const { return m_hdr; }

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeGL(int, int) override { update(); }
    bool event(QEvent *e) override {
        // At rest nothing else asks for a frame: redraw whenever the surface's size or scale changes
        if (e->type() == QEvent::DevicePixelRatioChange || e->type() == QEvent::Expose || e->type() == QEvent::ScreenChangeInternal)
            update();
        return QOpenGLWindow::event(e);
    }
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    QVector2D screenPoint(const QPointF &pos) const;
    void step(float dt);
    void scheduleFrame();
    // The idle turn's speed: the wallpaper's own animation, which the
    // Theme animations setting allows always, for the intro only, or never
    float idleSpeed() const;

    WallpaperController *m_controller;
    bool m_hdr;
    QOpenGLShaderProgram m_program;
    QOpenGLVertexArrayObject m_vao;
    bool m_ready = false;
    bool m_paused = false;
    Motion m_motion = MotionFull;
    QElapsedTimer m_clock;
    qint64 m_lastNs = 0;
    float m_time = 0;

    // The spin: a slow idle turn, a drag, and the momentum a drag leaves
    float m_yaw = 0.35f, m_pitch = 0.17f;
    float m_yawVelocity = 0.22f, m_pitchVelocity = 0;
    bool m_dragging = false;
    bool m_dragMoved = false;
    QPointF m_lastPointer;
    qint64 m_lastPointerNs = 0;

    int m_lightA = 0, m_lightB = 0;
    float m_lightMix = 0;
    LiquidTuning m_tuning;
    QTimer m_idleFrame;
};

class WallpaperController : public QObject {
public:
    explicit WallpaperController(bool requireTheme);
    void start();
    // The mark's sheets are there: from now on the light is published
    void marksReady();
    int light() const { return m_light; }
    void cycleLight(int delta);
    void summonPicker(const QString &source);

private:
    void syncScreens();
    void readTheme();
    void readMotion();
    void readHyprland();
    void connectEvents();

    bool m_requireTheme;
    QList<QPointer<PrismView>> m_views;
    QHash<QString, bool> m_hdrByScreen;
    QHash<QString, bool> m_coveredByScreen;
    int m_light = Liquid;
    Motion m_motion = MotionFull;
    LiquidTuning m_tuning;
    bool m_published = false;
    bool m_marksReady = false;
    QFileSystemWatcher m_watcher;
    QTimer m_themeDebounce;
    QTimer m_hyprDebounce;
    QLocalSocket m_events;
    QTimer m_reconnect;
    qint64 m_lastCycleMs = 0;
    QElapsedTimer m_clock;
};

PrismView::PrismView(QScreen *screen, WallpaperController *controller, bool hdr)
    : m_controller(controller), m_hdr(hdr) {
    QSurfaceFormat format;
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setSwapInterval(1);
    if (hdr) {
        format.setRedBufferSize(16);
        format.setGreenBufferSize(16);
        format.setBlueBufferSize(16);
        format.setAlphaBufferSize(16);
        format.setColorSpace(QColorSpace::SRgbLinear);
    }
    setFormat(format);
    setScreen(screen);
    setGeometry(screen->geometry());
    setTitle("Origami Prism");

    auto *layer = LayerShellQt::Window::get(this);
    layer->setScope("origami-prism");
    layer->setLayer(LayerShellQt::Window::LayerBottom);
    layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop | LayerShellQt::Window::AnchorBottom
                                                    | LayerShellQt::Window::AnchorLeft
                                                    | LayerShellQt::Window::AnchorRight));
    layer->setExclusiveZone(-1);
    layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    layer->setScreen(screen);

    m_idleFrame.setSingleShot(true);
    QObject::connect(&m_idleFrame, &QTimer::timeout, this, [this] { update(); });
    QObject::connect(this, &QOpenGLWindow::frameSwapped, this, [this] { scheduleFrame(); });
    m_clock.start();
}

PrismView::~PrismView() {
    makeCurrent();
    m_vao.destroy();
    doneCurrent();
}

void PrismView::setLight(int light) {
    if (light == m_lightB)
        return;
    if (m_motion == MotionStill) {
        setLightNow(light);
        return;
    }
    if (m_lightMix > 0.0f && m_lightMix < 1.0f && light == m_lightA) {
        // Turning back mid-fade: run the fade backwards from where it is
        std::swap(m_lightA, m_lightB);
        m_lightMix = 1.0f - m_lightMix;
    } else {
        m_lightA = m_lightMix >= 0.5f ? m_lightB : m_lightA;
        m_lightB = light;
        m_lightMix = 0.0f;
    }
    update();
}

void PrismView::setPaused(bool paused) {
    if (paused == m_paused)
        return;
    m_paused = paused;
    if (!paused) {
        m_lastNs = 0;
        update();
    }
}

void PrismView::setMotion(Motion motion) {
    if (motion == m_motion)
        return;
    m_motion = motion;
    if (motion == MotionStill) {
        // Stop where it is: no turn, no coasting, no fade
        m_yawVelocity = 0;
        m_pitchVelocity = 0;
        m_lightA = m_lightB;
        m_lightMix = 0;
    }
    m_lastNs = 0;
    update();
}

// Boot only: the stone turns for its first seconds on screen, then comes to rest
constexpr float kIntroSeconds = 6.0f;

float PrismView::idleSpeed() const {
    if (m_motion == MotionFull || (m_motion == MotionBootOnly && m_time < kIntroSeconds))
        return 0.22f;
    return 0.0f;
}

void PrismView::initializeGL() {
    m_vao.create();
    m_ready = buildProgram(m_program);
}

QVector2D PrismView::screenPoint(const QPointF &pos) const {
    return QVector2D(float(pos.x() - width() * 0.5) / height(), float(height() * 0.5 - pos.y()) / height());
}

void PrismView::step(float dt) {
    // The glass's own shimmer is animation too: it holds still with the turn
    if (m_motion == MotionFull || (m_motion == MotionBootOnly && m_time < kIntroSeconds + 4.0f))
        m_time += dt;
    if (!m_dragging && m_motion != MotionStill) {
        constexpr float restPitch = 0.17f;
        m_yawVelocity += (idleSpeed() - m_yawVelocity) * (1.0f - std::exp(-dt * 0.9f));
        m_pitchVelocity *= std::exp(-dt * 2.6f);
        m_pitch += m_pitchVelocity * dt;
        m_pitch += (restPitch - m_pitch) * (1.0f - std::exp(-dt * 0.7f));
        m_yaw += m_yawVelocity * dt;
    }
    m_pitch = std::clamp(m_pitch, -1.2f, 1.2f);
    m_yaw = std::remainder(m_yaw, 2.0f * float(M_PI));
    if (m_lightA != m_lightB) {
        m_lightMix = std::min(1.0f, m_lightMix + dt / 1.2f);
        if (m_lightMix >= 1.0f) {
            m_lightA = m_lightB;
            m_lightMix = 0.0f;
        }
    }
}

void PrismView::paintGL() {
    auto *gl = context()->extraFunctions();
    const qint64 now = m_clock.nsecsElapsed();
    const float dt = m_lastNs == 0 ? 0.0f : std::min(0.1f, float(now - m_lastNs) / 1e9f);
    m_lastNs = now;
    step(dt);

    const QSize pixels = size() * devicePixelRatio();
    gl->glViewport(0, 0, pixels.width(), pixels.height());
    if (!m_ready) {
        gl->glClearColor(0, 0, 0, 1);
        gl->glClear(GL_COLOR_BUFFER_BIT);
        return;
    }

    ShaderInputs in;
    in.rot = rotation(m_yaw, m_pitch);
    in.time = m_time;
    in.lightA = m_lightA;
    in.lightB = m_lightB;
    in.lightMix = m_lightMix;
    in.aspect = float(pixels.width()) / std::max(1, pixels.height());
    in.beam = traceBeam(in.rot, in.aspect);
    steadyFan(m_yaw, in.aspect, in.beam.exit, in.fanRed, in.fanViolet);
    in.output = m_hdr ? 1 : 0;
    in.liquidDispersion = m_tuning.dispersion;
    in.liquidHighlights = m_tuning.highlights;
    in.liquidRefraction = m_tuning.refraction;

    m_program.bind();
    setFrameUniforms(m_program, pixels, in);
    m_vao.bind();
    gl->glDrawArrays(GL_TRIANGLES, 0, 3);
}

void PrismView::scheduleFrame() {
    if (m_paused)
        return;
    const float idle = idleSpeed();
    const bool active = m_dragging || m_lightA != m_lightB || std::abs(m_yawVelocity - idle) > 0.02f
                        || std::abs(m_pitchVelocity) > 0.01f
                        || (m_motion != MotionStill && std::abs(m_pitch - 0.17f) > 0.002f);
    const bool winding = m_motion == MotionBootOnly && m_time < kIntroSeconds + 4.0f;
    if (active)
        update();
    else if (idle == 0.0f && !winding)
        m_yawVelocity = 0; // at rest: no more frames until something moves it
    else if (!m_idleFrame.isActive())
        m_idleFrame.start(33); // the idle turn needs no more than 30 frames a second
}

void PrismView::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton && coversPoint(rotation(m_yaw, m_pitch), screenPoint(e->position()))) {
        m_dragging = true;
        m_dragMoved = false;
        m_lastPointer = e->position();
        m_lastPointerNs = m_clock.nsecsElapsed();
        m_yawVelocity = 0;
        m_pitchVelocity = 0;
        setCursor(Qt::ClosedHandCursor);
        update();
        e->accept();
        return;
    }
    e->ignore();
}

void PrismView::mouseMoveEvent(QMouseEvent *e) {
    if (m_dragging) {
        const QPointF delta = e->position() - m_lastPointer;
        const qint64 now = m_clock.nsecsElapsed();
        const float dt = std::max(1e-3f, float(now - m_lastPointerNs) / 1e9f);
        const float perPixel = 3.4f / std::max(1, height());
        const float dyaw = float(delta.x()) * perPixel, dpitch = float(delta.y()) * perPixel;
        m_yaw += dyaw;
        m_pitch += dpitch;
        // Momentum from the last moments of the drag
        const float blend = std::min(1.0f, dt * 18.0f);
        m_yawVelocity += (dyaw / dt - m_yawVelocity) * blend;
        m_pitchVelocity += (dpitch / dt - m_pitchVelocity) * blend;
        m_dragMoved = m_dragMoved || delta.manhattanLength() > 2;
        m_lastPointer = e->position();
        m_lastPointerNs = now;
        update();
        return;
    }
    setCursor(coversPoint(rotation(m_yaw, m_pitch), screenPoint(e->position())) ? Qt::OpenHandCursor : Qt::ArrowCursor);
}

void PrismView::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton && m_dragging) {
        m_dragging = false;
        // A drag that paused before letting go leaves no momentum
        if (m_clock.nsecsElapsed() - m_lastPointerNs > 80'000'000) {
            m_yawVelocity = 0;
            m_pitchVelocity = 0;
        }
        if (m_motion == MotionStill) {
            // Paused: the stone stays where it is let go, without coasting
            m_yawVelocity = 0;
            m_pitchVelocity = 0;
        }
        m_yawVelocity = std::clamp(m_yawVelocity, -14.0f, 14.0f);
        m_pitchVelocity = std::clamp(m_pitchVelocity, -8.0f, 8.0f);
        setCursor(Qt::OpenHandCursor);
        update();
    }
}

void PrismView::mouseDoubleClickEvent(QMouseEvent *e) {
    // The desktop's own double-clicks, which this surface covers: the
    // background picker on the left button, the theme switcher on the right
    if (coversPoint(rotation(m_yaw, m_pitch), screenPoint(e->position())) && e->button() == Qt::LeftButton)
        return;
    if (e->button() == Qt::LeftButton)
        m_controller->summonPicker("backgrounds");
    else if (e->button() == Qt::RightButton)
        m_controller->summonPicker("themes");
}

void PrismView::wheelEvent(QWheelEvent *e) {
    const int dy = e->angleDelta().y();
    if (dy != 0)
        m_controller->cycleLight(dy > 0 ? -1 : 1);
}

WallpaperController::WallpaperController(bool requireTheme) : m_requireTheme(requireTheme) {
    m_clock.start();
    m_themeDebounce.setSingleShot(true);
    m_themeDebounce.setInterval(120);
    connect(&m_themeDebounce, &QTimer::timeout, this, [this] { readMotion(); readTheme(); });
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_themeDebounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_themeDebounce.start(); });

    m_hyprDebounce.setSingleShot(true);
    m_hyprDebounce.setInterval(90);
    connect(&m_hyprDebounce, &QTimer::timeout, this, [this] { readHyprland(); });
    m_reconnect.setSingleShot(true);
    m_reconnect.setInterval(2000);
    connect(&m_reconnect, &QTimer::timeout, this, [this] { connectEvents(); });
    connect(&m_events, &QLocalSocket::readyRead, this, [this] {
        while (m_events.canReadLine()) {
            const QByteArray line = m_events.readLine();
            static const QList<QByteArray> relevant = {"workspace",   "focusedmon",   "openwindow", "closewindow",
                                                       "movewindow",  "changefloatingmode", "fullscreen",
                                                       "activespecial", "monitoradded", "monitorremoved"};
            for (const QByteArray &name : relevant)
                if (line.startsWith(name + ">>") || line.startsWith(name + "v2>>")) {
                    m_hyprDebounce.start();
                    break;
                }
        }
    });
    connect(&m_events, &QLocalSocket::disconnected, this, [this] { m_reconnect.start(); });
    connect(&m_events, &QLocalSocket::errorOccurred, this, [this] { m_reconnect.start(); });

    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this] { syncScreens(); m_hyprDebounce.start(); });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this] { syncScreens(); });
}

void WallpaperController::start() {
    readMotion();
    readTheme();
    syncScreens();
    connectEvents();
    readHyprland();
}

void WallpaperController::syncScreens() {
    QList<QPointer<PrismView>> kept;
    for (const QPointer<PrismView> &view : std::as_const(m_views)) {
        if (!view)
            continue;
        const bool alive = QGuiApplication::screens().contains(view->screen());
        const QString name = alive ? view->screen()->name() : QString();
        if (!alive || m_hdrByScreen.value(name, false) != view->hdr()) {
            delete view.data();
            continue;
        }
        kept.append(view);
    }
    m_views = kept;
    for (QScreen *screen : QGuiApplication::screens()) {
        bool present = false;
        for (const QPointer<PrismView> &view : std::as_const(m_views))
            present = present || (view && view->screen() == screen);
        if (present)
            continue;
        auto *view = new PrismView(screen, this, m_hdrByScreen.value(screen->name(), false));
        view->setMotion(m_motion);
        view->setLiquidTuning(m_tuning);
        view->setLightNow(m_light);
        view->show();
        view->setPaused(m_coveredByScreen.value(screen->name(), false));
        m_views.append(view);
    }
}

void WallpaperController::readTheme() {
    const QString current = stateCurrent();
    const QStringList paths{current, current + "/theme"};
    for (const QString &path : paths)
        if (QFileInfo::exists(path) && !m_watcher.directories().contains(path))
            m_watcher.addPath(path);

    if (m_requireTheme && !themeHasPrismMarker(current)) {
        // The theme no longer asks for the wallpaper
        QCoreApplication::quit();
        return;
    }
    const QString background = QFileInfo(current + "/background").canonicalFilePath();
    const int light = lightForBackground(background);
    if (m_marksReady && (light != m_light || !m_published)) {
        m_published = true;
        publishLight(light);
    }
    if (light != m_light) {
        m_light = light;
        for (const QPointer<PrismView> &view : std::as_const(m_views))
            if (view)
                view->setLight(light);
    }
}

void WallpaperController::readMotion() {
    const QString config = origamiConfig();
    if (QFileInfo::exists(config) && !m_watcher.directories().contains(config))
        m_watcher.addPath(config);
    const QString settingsFile = config + "/settings.json";
    if (QFileInfo::exists(settingsFile) && !m_watcher.files().contains(settingsFile))
        m_watcher.addPath(settingsFile);
    m_tuning = readOrigamiSettings();
    m_motion = m_tuning.motion;
    for (const QPointer<PrismView> &view : std::as_const(m_views))
        if (view) {
            view->setMotion(m_motion);
            view->setLiquidTuning(m_tuning);
        }
}

void WallpaperController::marksReady() {
    m_marksReady = true;
    m_published = true;
    publishLight(m_light);
}

void WallpaperController::cycleLight(int delta) {
    const qint64 now = m_clock.elapsed();
    if (now - m_lastCycleMs < 350)
        return;
    m_lastCycleMs = now;
    QDir dir(stateCurrent() + "/theme/backgrounds");
    const QStringList files = dir.entryList({"*.png", "*.jpg", "*.jpeg", "*.webp"}, QDir::Files, QDir::Name);
    if (files.isEmpty())
        return;
    const QString currentName = QFileInfo(QFileInfo(stateCurrent() + "/background").canonicalFilePath()).fileName();
    int index = files.indexOf(currentName);
    index = index < 0 ? 0 : (index + delta + files.size()) % files.size();
    QProcess::startDetached("omarchy-theme-bg-set", {dir.filePath(files.at(index))});
}

void WallpaperController::summonPicker(const QString &source) {
    const QString payload = QString("{\"source\":\"%1\"}").arg(source);
    QProcess::startDetached("omarchy-shell", {"shell", "summon", "omarchy.image-picker", payload});
}

void WallpaperController::connectEvents() {
    const QString signature = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (signature.isEmpty())
        return;
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR", "/tmp");
    m_events.abort();
    m_events.connectToServer(runtime + "/hypr/" + signature + "/.socket2.sock");
}

// Which screens show the desktop: a screen whose workspace holds a tiled or
// fullscreen window shows none of it, so its wallpaper rests on its last frame.
// And which screens are in HDR, so their wallpaper outputs scRGB.
void WallpaperController::readHyprland() {
    auto run = [](const QStringList &args) {
        QProcess process;
        process.start("hyprctl", args);
        if (!process.waitForFinished(1500))
            return QJsonDocument();
        return QJsonDocument::fromJson(process.readAllStandardOutput());
    };
    const QJsonArray monitors = run({"-j", "monitors"}).array();
    const QJsonArray clients = run({"-j", "clients"}).array();
    if (monitors.isEmpty())
        return;

    QHash<QString, bool> covered, hdr;
    for (const QJsonValue &m : monitors) {
        const QJsonObject monitor = m.toObject();
        const QString name = monitor.value("name").toString();
        const int workspace = monitor.value("activeWorkspace").toObject().value("id").toInt();
        const int special = monitor.value("specialWorkspace").toObject().value("id").toInt();
        bool hidden = special != 0;
        for (const QJsonValue &c : clients) {
            const QJsonObject client = c.toObject();
            if (client.value("workspace").toObject().value("id").toInt() != workspace)
                continue;
            if (!client.value("mapped").toBool(true) || client.value("hidden").toBool(false))
                continue;
            if (!client.value("floating").toBool() || client.value("fullscreen").toInt() > 0)
                hidden = true;
        }
        covered.insert(name, hidden);
        const QString preset = monitor.value("colorManagementPreset").toString().toLower();
        const QString force = qEnvironmentVariable("ORIGAMI_WALLPAPER_HDR");
        hdr.insert(name, force == "1" || (force != "0" && preset.contains("hdr")));
    }
    m_coveredByScreen = covered;
    const bool hdrChanged = hdr != m_hdrByScreen;
    m_hdrByScreen = hdr;
    if (hdrChanged)
        syncScreens();
    for (const QPointer<PrismView> &view : std::as_const(m_views))
        if (view)
            view->setPaused(m_coveredByScreen.value(view->screen()->name(), false));
}

} // namespace

namespace {

constexpr int kMarkSuper = 4;        // rays per mark pixel, each way
constexpr float kMarkPitch = 0.17f;  // the wallpaper's resting tilt
// At 16 px the wallpaper's own exposure leaves the stone a dark smudge with a
// bright point: lifted, it reads as clear, lit glass. Its edges, a pixel on a
// stone some 500 high on the wallpaper, are a hairline here too.
constexpr float kMarkExposure = 3.0f;
constexpr float kMarkLine = 0.5f;

QString markSheetDir() {
    return qEnvironmentVariable("XDG_STATE_HOME", QDir::homePath() + "/.local/state") + "/origami/mark";
}

// The frame: the stone, centred at the origin, over a whole turn, with room
// for the sparks at its corners.
void markFraming(QVector2D &centre, float &span) {
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    const QVector3D ro(0, 0, kCameraZ);
    constexpr int grid = 240, turns = 24;
    for (int k = 0; k < turns; ++k) {
        const Rotation r = rotation(k * 2.0f * float(M_PI) / turns, kMarkPitch);
        const QVector3D lro = rotateBack(r, ro);
        for (int j = 0; j <= grid; ++j)
            for (int i = 0; i <= grid; ++i) {
                const float x = -0.4f + 0.8f * i / grid, y = -0.4f + 0.8f * j / grid;
                if (!hitStone(lro, rotateBack(r, QVector3D(x, y, -kFocal).normalized())))
                    continue;
                x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
            }
    }
    centre = QVector2D((x0 + x1) * 0.5f, (y0 + y1) * 0.5f);
    span = std::max(x1 - x0, y1 - y0) * 1.10f;
}

// Draws the mark: the stone alone, framed over a whole turn, in one light at
// one turn, into a square of premultiplied pixels.
class MarkRenderer {
public:
    explicit MarkRenderer(int size) : m_size(size), m_big(size * kMarkSuper) {}

    bool init() {
        QSurfaceFormat format;
        format.setVersion(3, 3);
        format.setProfile(QSurfaceFormat::CoreProfile);
        m_context.setFormat(format);
        if (!m_context.create())
            return false;
        m_surface.setFormat(m_context.format());
        m_surface.create();
        if (!m_context.makeCurrent(&m_surface))
            return false;
        m_gl = m_context.extraFunctions();
        if (!buildProgram(m_program))
            return false;
        QVector2D centre;
        float span = 1;
        markFraming(centre, span);
        m_program.setUniformValue("uMark", 1);
        m_program.setUniformValue("uMarkCentre", centre);
        m_program.setUniformValue("uMarkSpan", span);
        m_program.setUniformValue("uLinePx", kMarkLine * m_size / kMarkSize);
        m_program.setUniformValue("uExposure", kMarkExposure);
        m_program.setUniformValue("uPos", QVector2D(0, 0));
        QOpenGLFramebufferObjectFormat fboFormat;
        fboFormat.setInternalTextureFormat(0x8814 /* GL_RGBA32F */);
        m_fbo = std::make_unique<QOpenGLFramebufferObject>(QSize(m_big, m_big), fboFormat);
        m_fbo->bind();
        m_gl->glViewport(0, 0, m_big, m_big);
        m_vao.create();
        m_vao.bind();
        m_pixels.resize(size_t(m_big) * m_big * 4);
        return true;
    }

    // Into `out` (Format_RGBA8888_Premultiplied) with its top left at ox, oy
    void draw(int light, float yaw, QImage &out, int ox = 0, int oy = 0) {
        constexpr float aspect = 16.0f / 9.0f;
        ShaderInputs in;
        in.rot = rotation(yaw, kMarkPitch);
        in.time = 12.0f;
        in.lightA = in.lightB = light;
        in.aspect = aspect;
        in.beam = traceBeam(in.rot, aspect);
        steadyFan(yaw, aspect, in.beam.exit, in.fanRed, in.fanViolet);
        setFrameUniforms(m_program, QSize(m_big, m_big), in);
        m_gl->glDrawArrays(GL_TRIANGLES, 0, 3);
        m_gl->glReadPixels(0, 0, m_big, m_big, GL_RGBA, GL_FLOAT, m_pixels.data());
        for (int y = 0; y < m_size; ++y) {
            uchar *row = out.scanLine(oy + m_size - 1 - y) + ox * 4;
            for (int x = 0; x < m_size; ++x) {
                float sum[4] = {0, 0, 0, 0};
                for (int dy = 0; dy < kMarkSuper; ++dy)
                    for (int dx = 0; dx < kMarkSuper; ++dx) {
                        const float *p = &m_pixels[(size_t(y * kMarkSuper + dy) * m_big + (x * kMarkSuper + dx)) * 4];
                        const float a = std::clamp(p[3], 0.0f, 1.0f);
                        for (int c = 0; c < 3; ++c)
                            sum[c] += std::clamp(p[c], 0.0f, 1.0f) * a;
                        sum[3] += a;
                    }
                const float n = float(kMarkSuper * kMarkSuper);
                for (int c = 0; c < 4; ++c)
                    row[x * 4 + c] = uchar(std::clamp(std::lround(255.0f * sum[c] / n), 0L, 255L));
            }
        }
    }

private:
    int m_size, m_big;
    QOpenGLContext m_context;
    QOffscreenSurface m_surface;
    QOpenGLExtraFunctions *m_gl = nullptr;
    QOpenGLShaderProgram m_program;
    std::unique_ptr<QOpenGLFramebufferObject> m_fbo;
    QOpenGLVertexArrayObject m_vao;
    std::vector<float> m_pixels;
};

bool renderMarkSheets(const QString &dir) {
    MarkRenderer renderer(kMarkSize);
    if (!renderer.init())
        return false;
    QDir().mkpath(dir);
    const int rows = (kMarkFrames + kMarkColumns - 1) / kMarkColumns;
    for (int light = 0; light < LightCount; ++light) {
        QImage sheet(kMarkSize * kMarkColumns, kMarkSize * rows, QImage::Format_RGBA8888_Premultiplied);
        sheet.fill(Qt::transparent);
        for (int f = 0; f < kMarkFrames; ++f)
            renderer.draw(light, f * 2.0f * float(M_PI) / kMarkFrames, sheet, (f % kMarkColumns) * kMarkSize,
                          (f / kMarkColumns) * kMarkSize);
        const QString path = dir + "/" + lightName(light) + ".png";
        const QString temp = path + ".part";
        if (!sheet.save(temp, "PNG") || (QFile::exists(path) && !QFile::remove(path)) || !QFile::rename(temp, path))
            return false;
    }
    return true;
}

} // namespace

int renderPrismMarks(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    const QStringList args = app.arguments();
    const int at = args.indexOf("--mark-render");
    const QString dir = at + 1 < args.size() ? args.at(at + 1) : markSheetDir();
    return renderMarkSheets(dir) ? 0 : 1;
}

int runPrismWallpaper(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("origami-prism");
    app.setDesktopFileName("origami-prism");
    app.setQuitOnLastWindowClosed(false);
    if (!QGuiApplication::platformName().startsWith("wayland")) {
        qWarning("The Prism wallpaper needs a Wayland session");
        return 1;
    }
    if (QFileInfo::exists(qEnvironmentVariable("XDG_STATE_HOME", QDir::homePath() + "/.local/state")
                          + "/origami/disabled.json"))
        return 0;

    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR", QDir::tempPath());
    QLockFile lock(runtime + "/origami-prism.lock");
    if (!lock.tryLock())
        return 0; // already running

    // --wallpaper-any runs it whatever the theme, for trying it out
    const bool requireTheme = !app.arguments().contains("--wallpaper-any");
    if (requireTheme && !themeHasPrismMarker(stateCurrent()))
        return 0;

    WallpaperController controller(requireTheme);
    QObject::connect(&app, &QCoreApplication::aboutToQuit, [] {
        QFile::remove(markLightPath());
    });
    static const QByteArray markLightFile = QFile::encodeName(markLightPath());
    for (int sig : {SIGTERM, SIGINT, SIGHUP})
        std::signal(sig, [](int caught) {
            ::unlink(markLightFile.constData());
            std::signal(caught, SIG_DFL);
            std::raise(caught);
        });
    controller.start();
    controller.marksReady();
    return app.exec();
}

int renderPrismStill(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    const QStringList args = app.arguments();
    const int at = args.indexOf("--wallpaper-render");
    const QStringList rest = args.mid(at + 1);
    if (rest.size() < 2) {
        fprintf(stderr, "usage: omagami --wallpaper-render <light> <out.png> [width height yaw pitch time]\n");
        return 2;
    }
    int light = -1;
    for (int l = 0; l < LightCount; ++l)
        if (lightName(l) == rest.at(0))
            light = l;
    if (light < 0) {
        fprintf(stderr, "unknown light %s\n", qPrintable(rest.at(0)));
        return 2;
    }
    const QString out = rest.at(1);
    const int w = rest.size() > 2 ? rest.at(2).toInt() : 2560;
    const int h = rest.size() > 3 ? rest.at(3).toInt() : 1440;
    const float yaw = rest.size() > 4 ? rest.at(4).toFloat() * float(M_PI) / 180.0f : 0.245f;
    const float pitch = rest.size() > 5 ? rest.at(5).toFloat() * float(M_PI) / 180.0f : 0.17f;
    const float time = rest.size() > 6 ? rest.at(6).toFloat() : 12.0f;

    QSurfaceFormat format;
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    QOpenGLContext context;
    context.setFormat(format);
    if (!context.create())
        return 1;
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    context.makeCurrent(&surface);
    auto *gl = context.extraFunctions();

    QOpenGLShaderProgram program;
    if (!buildProgram(program))
        return 1;
    // Twice the size, then averaged down: the still's edges are clean
    const QSize big(w * 2, h * 2);
    QOpenGLFramebufferObjectFormat fboFormat;
    fboFormat.setInternalTextureFormat(0x8814 /* GL_RGBA32F */);
    QOpenGLFramebufferObject fbo(big, fboFormat);
    fbo.bind();
    gl->glViewport(0, 0, big.width(), big.height());
    QOpenGLVertexArrayObject vao;
    vao.create();
    vao.bind();

    ShaderInputs in;
    in.rot = rotation(yaw, pitch);
    in.time = time;
    in.lightA = in.lightB = light;
    in.aspect = float(w) / h;
    in.beam = traceBeam(in.rot, in.aspect);
    steadyFan(yaw, in.aspect, in.beam.exit, in.fanRed, in.fanViolet);
    setFrameUniforms(program, big, in);
    gl->glDrawArrays(GL_TRIANGLES, 0, 3);

    std::vector<float> pixels(size_t(big.width()) * big.height() * 4);
    gl->glReadPixels(0, 0, big.width(), big.height(), GL_RGBA, GL_FLOAT, pixels.data());
    QImage image(w, h, QImage::Format_RGB888);
    for (int y = 0; y < h; ++y) {
        uchar *row = image.scanLine(h - 1 - y);
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                float s = 0;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx)
                        s += pixels[(size_t(2 * y + dy) * big.width() + (2 * x + dx)) * 4 + c];
                row[x * 3 + c] = uchar(std::clamp(std::lround(255.0f * s / 4.0f), 0L, 255L));
            }
    }
    return image.save(out) ? 0 : 1;
}
