#include "flyoutwindow.h"

#include <LayerShellQt/Window>
#include <QCoreApplication>
#include <QMouseEvent>
#include <QPainter>

#include "flyoutview.h"
#include "origamiclient.h"
#include "style.h"

FlyoutWindow::FlyoutWindow(FlyoutView *view, OrigamiClient *client, bool layerShell, QWidget *parent)
    : QWidget(parent), m_view(view), m_client(client), m_layerShell(layerShell) {
    setAttribute(Qt::WA_TranslucentBackground);
    setWindowTitle(QStringLiteral("Origami Flyout"));
    view->setParent(this);
    connect(view, &FlyoutView::finished, this, &FlyoutWindow::Hide);
    connect(&m_dim, &Spring::changed, this, qOverload<>(&QWidget::update));
    connect(&m_dim, &Spring::settled, this, [this] {
        if (m_dim.target() == 0 && m_layerShell)
            hide();
    });
    if (layerShell) {
        winId();
        auto *layer = LayerShellQt::Window::get(windowHandle());
        layer->setLayer(LayerShellQt::Window::LayerOverlay);
        layer->setScope(QStringLiteral("origami-flyout"));
        layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop) | LayerShellQt::Window::AnchorBottom
                          | LayerShellQt::Window::AnchorLeft | LayerShellQt::Window::AnchorRight);
        layer->setExclusiveZone(-1);
        layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
        layer->setWantsToBeOnActiveScreen(true);
    }
}

QRect FlyoutWindow::panelRect() const {
    const QSize s = m_view->sizeHint().boundedTo(size() - QSize(40, 40));
    return QRect((width() - s.width()) / 2, height() - s.height() - 48, s.width(), s.height());
}

void FlyoutWindow::resizeEvent(QResizeEvent *) { m_view->setGeometry(panelRect()); }

void FlyoutWindow::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(), Style::alpha(QColor(0, 0, 0), 0.18 * qBound<qreal>(0, m_dim.value(), 1)));
}

void FlyoutWindow::mouseReleaseEvent(QMouseEvent *event) {
    if (!m_view->geometry().contains(event->position().toPoint()))
        Hide();
}

void FlyoutWindow::Toggle() {
    if (isVisible() && m_dim.target() > 0)
        Hide();
    else
        Show(QStringLiteral("themes"));
}

void FlyoutWindow::Show(const QString &tab) {
    if (m_layerShell && windowHandle())
        LayerShellQt::Window::get(windowHandle())->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityExclusive);
    m_view->show();
    show();
    raise();
    activateWindow();
    m_view->setGeometry(panelRect());
    m_dim.setTarget(1);
    m_view->open(tab == "wallpapers" ? FlyoutView::Wallpapers : FlyoutView::Themes);
}

void FlyoutWindow::Hide() {
    if (m_layerShell && windowHandle())
        LayerShellQt::Window::get(windowHandle())->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    m_view->hide();
    m_dim.setTarget(0);
}

void FlyoutWindow::Quit() { QCoreApplication::quit(); }

QString FlyoutWindow::KeyStatus() { return m_keyStatus; }
