#include "spotlightwindow.h"

#include <LayerShellQt/Window>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusReply>
#include <QMouseEvent>
#include <QPainter>

#include "origamiclient.h"
#include "settings.h"
#include "spotlightview.h"
#include "style.h"

SpotlightWindow::SpotlightWindow(SpotlightView *view, OrigamiClient *client, Settings *settings, bool layerShell, QWidget *parent)
    : QWidget(parent), m_view(view), m_client(client), m_settings(settings), m_layerShell(layerShell) {
    setAttribute(Qt::WA_TranslucentBackground);
    setWindowTitle(QStringLiteral("Origami Spotlight"));
    view->setParent(this);
    connect(view, &SpotlightView::resized, this, &SpotlightWindow::place);
    connect(view, &SpotlightView::finished, this, &SpotlightWindow::Hide);
    connect(&m_dim, &Spring::changed, this, qOverload<>(&QWidget::update));
    connect(&m_dim, &Spring::settled, this, [this] {
        if (m_dim.target() == 0 && m_layerShell)
            hide();
    });
    if (layerShell) {
        winId();
        auto *layer = LayerShellQt::Window::get(windowHandle());
        layer->setLayer(LayerShellQt::Window::LayerOverlay);
        layer->setScope(QStringLiteral("origami-spotlight"));
        layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop) | LayerShellQt::Window::AnchorBottom
                          | LayerShellQt::Window::AnchorLeft | LayerShellQt::Window::AnchorRight);
        // Over everything, bars included, and not pushed aside by them.
        layer->setExclusiveZone(-1);
        layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
        layer->setWantsToBeOnActiveScreen(true);
    }
}

bool SpotlightWindow::dropsFromIsland() const {
    // Like Omarchy's menus on an island bar: Spotlight drops out of it.
    return m_settings->text("spotlight.place") == "auto" && m_settings->text("bar.style") == "island"
           && m_settings->text("bar.position") == "top" && m_client->module("origami.bar").enabled;
}

QRect SpotlightWindow::panelRect() const {
    const QSize s = m_view->sizeHint().boundedTo(size() - QSize(40, 40));
    const int x = (width() - s.width()) / 2;
    const int y = dropsFromIsland() ? 36 + 6 + 8 : int(height() * 0.2);
    return QRect(x, y, s.width(), s.height());
}

void SpotlightWindow::place() { m_view->setGeometry(panelRect()); }

void SpotlightWindow::resizeEvent(QResizeEvent *) { place(); }

void SpotlightWindow::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), Style::alpha(QColor(0, 0, 0), 0.28 * qBound<qreal>(0, m_dim.value(), 1)));
}

void SpotlightWindow::mouseReleaseEvent(QMouseEvent *event) {
    if (!m_view->geometry().contains(event->position().toPoint()))
        Hide();
}

void SpotlightWindow::Toggle() {
    if (isVisible() && m_dim.target() > 0)
        Hide();
    else {
        auto request = QDBusMessage::createMethodCall("io.github.shaddickdev.Origami.SpotlightContext",
            "/io/github/shaddickdev/Origami/App", "io.github.shaddickdev.Origami.App1", "ToggleSpotlight");
        request.setAutoStartService(false);
        const QDBusReply<bool> handled = QDBusConnection::sessionBus().call(request, QDBus::Block, 200);
        if (!handled.isValid() || !handled.value())
            Show({});
    }
}

void SpotlightWindow::Show(const QString &query) {
    m_client->refreshThemes();
    if (m_layerShell && windowHandle())
        LayerShellQt::Window::get(windowHandle())->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
    m_view->show();
    show();
    raise();
    activateWindow();
    place();
    m_dim.setTarget(1);
    m_view->open(query);
}

void SpotlightWindow::Hide() {
    if (m_layerShell && windowHandle())
        LayerShellQt::Window::get(windowHandle())->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    m_view->hide();
    m_dim.setTarget(0);
}

void SpotlightWindow::Quit() { QCoreApplication::quit(); }

QString SpotlightWindow::KeyStatus() { return m_keyStatus; }
