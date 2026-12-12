// origami-snap: the snap-layout picker, started by its key (Super + Z, while
// the frame organiser is on). It asks origamid for the
// layouts and the frames on this workspace, shows the picker over the
// display, has origamid place each frame picked, and quits.

#include <LayerShellQt/Window>
#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QProcess>
#include <QTimer>
#include <QVBoxLayout>

#include "settings.h"
#include "snapview.h"
#include "style.h"
#include "theme.h"
#include "translator.h"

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

    QWidget window;
    window.setAttribute(Qt::WA_TranslucentBackground);
    window.setWindowTitle(QStringLiteral("Origami Snap"));
    auto *col = new QVBoxLayout(&window);
    col->setContentsMargins(0, 0, 0, 0);
    auto *view = new SnapView(&window);
    view->setLayouts(layouts);
    view->setFrames(frames);
    col->addWidget(view);
    if (!preview) {
        window.winId();
        auto *layer = LayerShellQt::Window::get(window.windowHandle());
        layer->setLayer(LayerShellQt::Window::LayerOverlay);
        layer->setScope(QStringLiteral("origami-snap"));
        layer->setAnchors(LayerShellQt::Window::AnchorTop);
        layer->setMargins(QMargins(0, 60, 0, 0));
        layer->setExclusiveZone(-1);
        layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
        layer->setWantsToBeOnActiveScreen(true);
    }
    // What was placed where, to remember as a snap group.
    QString placedLayout;
    QStringList placed;
    const QString focused = frames.isEmpty() ? QString() : frames.first().address;
    QObject::connect(view, &SnapView::put, &app,
                     [preview, focused, &placedLayout, &placed](const QString &layout, int zone, const QString &address) {
                         if (preview)
                             return;
                         QStringList args{"frame", "put", layout, QString::number(zone)};
                         if (!address.isEmpty())
                             args << address;
                         QProcess::execute(qEnvironmentVariable("ORIGAMID", QStringLiteral("origamid")), args);
                         placedLayout = layout;
                         placed << QStringLiteral("%1=%2").arg(zone).arg(address.isEmpty() ? focused : address);
                     });
    // Two frames or more snapped together make a group: Super + Z, then G,
    // puts it back together later.
    QObject::connect(view, &SnapView::finished, &app, [&placedLayout, &placed] {
        if (placed.size() >= 2)
            QProcess::execute(qEnvironmentVariable("ORIGAMID", QStringLiteral("origamid")),
                              QStringList{"frame", "group", "save", placedLayout} + placed);
        QCoreApplication::quit();
    });
    QObject::connect(view, &SnapView::restoreGroup, &app, [preview] {
        if (!preview)
            QProcess::execute(qEnvironmentVariable("ORIGAMID", QStringLiteral("origamid")),
                              QStringList{"frame", "group", "restore"});
        QCoreApplication::quit();
    });
    // The view grows when it starts offering frames.
    QObject::connect(view, &SnapView::put, &window, [&window, view] {
        QTimer::singleShot(0, &window, [&window, view] { window.resize(view->sizeHint()); });
    });
    window.resize(view->sizeHint());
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
