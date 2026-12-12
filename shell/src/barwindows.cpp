#include "barwindows.h"

#include <LayerShellQt/Window>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPointer>
#include <QProcess>
#include <QScreen>
#include <QStandardPaths>

#include "barview.h"
#include "settings.h"

BarWindows::BarWindows(OrigamiClient *client, Settings *settings, QObject *parent)
    : QObject(parent), m_client(client), m_settings(settings) {}

void BarWindows::start() {
    for (QScreen *s : QGuiApplication::screens())
        add(s);
    connect(qApp, &QGuiApplication::screenAdded, this, &BarWindows::add);
    connect(qApp, &QGuiApplication::screenRemoved, this, [this](QScreen *s) {
        if (auto bar = m_bars.take(s)) {
            bar->disconnect(this);
            bar->deleteLater();
        }
    });
}

void BarWindows::Quit() { QCoreApplication::quit(); }

void BarWindows::add(QScreen *screen) {
    auto *bar = new BarView(m_client, m_settings, screen->name());
    bar->setWindowTitle(QStringLiteral("Origami bar"));
    bar->setAttribute(Qt::WA_DeleteOnClose);
    bar->winId();
    auto *layer = LayerShellQt::Window::get(bar->windowHandle());
    layer->setLayer(LayerShellQt::Window::LayerTop);
    layer->setScope(QStringLiteral("origami-bar"));
    layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    layer->setScreen(screen);
    m_bars.insert(screen, bar);
    shape(bar, screen);
    QPointer<QScreen> scr(screen);
    QPointer<BarView> b(bar);
    connect(bar, &BarView::shapeChanged, bar, [this, b, scr] {
        if (b && scr)
            shape(b, scr);
    });
    connect(screen, &QScreen::geometryChanged, bar, [this, b, scr] {
        if (b && scr)
            shape(b, scr);
    });
    connect(bar, &BarView::openApp, this, [] {
        // The installed app, or the one built beside this bar.
        QString exe = QStandardPaths::findExecutable(QStringLiteral("origami"));
        const QString sibling = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("../app/origami"));
        if (exe.isEmpty() && QFileInfo(sibling).isExecutable())
            exe = sibling;
        if (!exe.isEmpty())
            QProcess::startDetached(exe, {});
    });
    bar->show();
}

void BarWindows::shape(BarView *bar, QScreen *screen) {
    using W = LayerShellQt::Window;
    auto *layer = W::get(bar->windowHandle());
    const QString edge = bar->edge();
    W::Anchors anchors;
    W::Anchor at = edge == "bottom" ? W::AnchorBottom : edge == "left" ? W::AnchorLeft : edge == "right" ? W::AnchorRight : W::AnchorTop;
    anchors |= at;
    // A strip or floating bar spans the edge; an island sits in its middle.
    if (bar->barStyle() != "island")
        anchors |= bar->vertical() ? W::Anchors(W::AnchorTop) | W::AnchorBottom : W::Anchors(W::AnchorLeft) | W::AnchorRight;
    layer->setAnchors(anchors);
    layer->setExclusiveEdge(at);
    // Tucked away, it keeps no room for itself; windows use the whole screen.
    layer->setExclusiveZone(m_settings->boolValue("bar.autohide") ? 0 : bar->thickness() + bar->gap());
    const QSize size = bar->wanted(screen->size());
    layer->setDesiredSize(size);
    bar->resize(size);
    bar->update();
}
