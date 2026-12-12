// origami-snap: the snap-layout picker, started by its key (Super + Z, while
// the frame organiser is on). It asks origamid for the
// layouts and the frames on this workspace, shows the picker over the
// display, has origamid place each frame picked, and quits.

#include <LayerShellQt/Window>
#include <QApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QProcess>
#include <QTimer>
#include <QVBoxLayout>

#include "settings.h"
#include "snapview.h"
#include "style.h"
#include "theme.h"
#include "translator.h"

static const QString kName = QStringLiteral("io.github.shaddickdev.Origami.Snap");
static const QString kPath = QStringLiteral("/io/github/shaddickdev/Origami/Snap");

class SnapOverlay : public QWidget {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.shaddickdev.Origami.Snap1")

public:
    SnapOverlay(SnapView *view, bool layerShell) : m_view(view), m_layerShell(layerShell) {
        setAttribute(Qt::WA_TranslucentBackground);
        setWindowTitle(QStringLiteral("Origami Snap"));
        view->setParent(this);
        if (layerShell) {
            winId();
            auto *layer = LayerShellQt::Window::get(windowHandle());
            layer->setLayer(LayerShellQt::Window::LayerOverlay);
            layer->setScope(QStringLiteral("origami-snap"));
            // Full-screen transparent overlay: prevents Hyprland's follow_mouse from
            // changing activewindow while moving to click, and closes on outside click.
            layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop)
                              | LayerShellQt::Window::AnchorBottom | LayerShellQt::Window::AnchorLeft
                              | LayerShellQt::Window::AnchorRight);
            layer->setExclusiveZone(-1);
            layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
            layer->setWantsToBeOnActiveScreen(true);
        }
    }

    void place() {
        const QSize s = m_view->sizeHint();
        if (!m_layerShell) {
            resize(s);
            m_view->setGeometry(QRect(QPoint(0, 0), s));
            return;
        }
        const QSize fit = s.boundedTo(size() - QSize(40, 40));
        m_view->setGeometry(QRect((width() - fit.width()) / 2, 60, fit.width(), fit.height()));
    }

public slots:
    Q_SCRIPTABLE void Quit() { QCoreApplication::quit(); }

protected:
    void resizeEvent(QResizeEvent *) override { place(); }
    void mouseReleaseEvent(QMouseEvent *event) override {
        if (m_layerShell && !m_view->geometry().contains(event->position().toPoint()))
            emit m_view->finished();
    }

private:
    SnapView *m_view;
    bool m_layerShell;
};

static QJsonDocument origamid(const QStringList &args) {
    QProcess p;
    // ORIGAMID points at another origamid, such as a build being tried.
    p.start(qEnvironmentVariable("ORIGAMID", QStringLiteral("origamid")), args);
    if (!p.waitForFinished(5000) || p.exitCode() != 0)
        return {};
    return QJsonDocument::fromJson(p.readAllStandardOutput());
}

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("origami-snap");
    app.setDesktopFileName("origami");
    QApplication::setStyle("Fusion");
    const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT");
    const bool preview = app.arguments().contains("--preview") || !shot.isEmpty();

    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!preview && bus.isConnected() && bus.interface() && bus.interface()->isServiceRegistered(kName)) {
        // Already open: pressing Super + Z again closes it cleanly.
        bus.call(QDBusMessage::createMethodCall(kName, kPath, "io.github.shaddickdev.Origami.Snap1", "Quit"));
        return 0;
    }

    Translator translator;
    app.installTranslator(&translator);
    Theme theme;
    Settings settings;
    Style::get().install(&theme, &settings);

    QList<SnapView::Layout> layouts;
    QList<SnapView::Frame> frames;
    for (const QJsonValue &v : origamid({"frame", "layouts"}).array()) {
        const QJsonArray pair = v.toArray();
        SnapView::Layout l{pair.at(0).toString(), {}};
        for (const QJsonValue &z : pair.at(1).toArray()) {
            const QJsonArray f = z.toArray();
            l.zones << QRectF(QPointF(f.at(0).toDouble(), f.at(1).toDouble()), QPointF(f.at(2).toDouble(), f.at(3).toDouble()));
        }
        layouts << l;
    }
    if (preview) {
        // Made-up frames, so screenshots never show the user's.
        frames = {{"0x1", "Terminal", "~", true}, {"0x2", "Browser", "Paper folding, a short history"}, {"0x3", "Editor", "notes.md"}};
    } else {
        for (const QJsonValue &v : origamid({"frame", "here"}).array()) {
            const QJsonObject o = v.toObject();
            frames << SnapView::Frame{o["address"].toString(), o["class"].toString(), o["title"].toString(),
                                      o["focused"].toBool()};
        }
        if (frames.isEmpty() || !frames.first().focused)
            return 0; // Nothing focused: nothing to snap.
    }
    if (layouts.isEmpty())
        return 1;

    auto *view = new SnapView;
    view->setLayouts(layouts);
    view->setFrames(frames);
    SnapOverlay window(view, !preview);
    if (!preview && bus.isConnected()) {
        bus.registerObject(kPath, &window, QDBusConnection::ExportScriptableSlots);
        if (!bus.registerService(kName)) {
            bus.call(QDBusMessage::createMethodCall(kName, kPath, "io.github.shaddickdev.Origami.Snap1", "Quit"));
            return 0;
        }
    }

    // What was placed where, to remember as a snap group.
    QString placedLayout;
    QStringList placed;
    const QString focused = frames.isEmpty() ? QString() : frames.first().address;
    QObject::connect(view, &SnapView::put, &app,
                     [preview, focused, &placedLayout, &placed](const QString &layout, int zone, const QString &address) {
                         if (preview)
                             return;
                         const QString target = address.isEmpty() ? focused : address;
                         QStringList args{"frame", "put", layout, QString::number(zone)};
                         if (!target.isEmpty())
                             args << target;
                         QProcess::execute(qEnvironmentVariable("ORIGAMID", QStringLiteral("origamid")), args);
                         placedLayout = layout;
                         placed << QStringLiteral("%1=%2").arg(zone).arg(target);
                     });
    // Two frames or more snapped together make a group: Super + Z, then G,
    // puts it back together later.
    QObject::connect(view, &SnapView::finished, &app, [&placedLayout, &placed] {
        if (placed.size() >= 2)
            QProcess::execute(qEnvironmentVariable("ORIGAMID", QStringLiteral("origamid")),
                              QStringList{"frame", "group", "save", placedLayout} + placed);
        QCoreApplication::quit();
    });
    QObject::connect(view, &SnapView::restoreGroup, &app, [preview, focused] {
        if (!preview) {
            QStringList args{"frame", "group", "restore"};
            if (!focused.isEmpty())
                args << focused;
            QProcess::execute(qEnvironmentVariable("ORIGAMID", QStringLiteral("origamid")), args);
        }
        QCoreApplication::quit();
    });
    // The view grows when it starts offering frames.
    QObject::connect(view, &SnapView::put, &window, [&window] {
        QTimer::singleShot(0, &window, [&window] { window.place(); });
    });
    window.place();
    window.show();
    view->setFocus();

    if (!shot.isEmpty()) {
        if (qEnvironmentVariableIsSet("ORIGAMI_SNAP_FILLING"))
            QMetaObject::invokeMethod(view, [view] {
                QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                QCoreApplication::sendEvent(view, &enter);
            });
        QTimer::singleShot(800, &window, [&window, shot] {
            window.grab().save(shot);
            QCoreApplication::quit();
        });
    }
    return app.exec();
}

#include "snap_main.moc"
