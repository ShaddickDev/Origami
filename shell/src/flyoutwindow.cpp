#include "flyoutwindow.h"

#include <LayerShellQt/Window>
#include <QCoreApplication>
#include <QMouseEvent>
#include <QPainter>

#include "flyoutview.h"
#include "origamiclient.h"
#include "settings.h"
#include "style.h"

FlyoutWindow::FlyoutWindow(FlyoutView *view, OrigamiClient *client, Settings *settings, bool layerShell, QWidget *parent)
    : QWidget(parent), m_view(view), m_client(client), m_settings(settings), m_layerShell(layerShell) {
    setAttribute(Qt::WA_TranslucentBackground);
    setWindowTitle(QStringLiteral("Origami Flyout"));
    view->setParent(this);
    connect(view, &FlyoutView::finished, this, &FlyoutWindow::Hide);
    if (m_settings) {
        connect(m_settings, &Settings::changed, this, [this](const QString &k) {
            if (k == "bar.style" || k == "bar.position" || k == "bar.thickness" || k == "bar.islandOffset")
                m_view->setGeometry(panelRect());
        });
    }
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

bool FlyoutWindow::dropsFromIsland() const {
    return m_settings && m_settings->text("bar.style") == "island" && m_client && m_client->module("origami.bar").enabled;
}

QRect FlyoutWindow::panelRect() const {
    const QSize s = m_view->sizeHint().boundedTo(size() - QSize(40, 40));
    if (dropsFromIsland()) {
        const QString edge = m_settings->text("bar.position");
        const int thick = qBound(24, m_settings->intValue("bar.thickness"), 80);
        const qreal off = qBound(0, m_settings->intValue("bar.islandOffset"), 100) / 100.0;
        const int maxX = qMax(20, width() - s.width() - 20);
        const int maxY = qMax(20, height() - s.height() - 20);
        if (edge == "bottom") {
            const int x = qBound(20, qRound(width() * off - s.width() / 2.0), maxX);
            return QRect(x, qMax(20, height() - s.height() - thick - 4), s.width(), s.height());
        }
        if (edge == "left") {
            const int y = qBound(20, qRound(height() * off - s.height() / 2.0), maxY);
            return QRect(thick + 4, y, s.width(), s.height());
        }
        if (edge == "right") {
            const int y = qBound(20, qRound(height() * off - s.height() / 2.0), maxY);
            return QRect(qMax(20, width() - s.width() - thick - 4), y, s.width(), s.height());
        }
        const int x = qBound(20, qRound(width() * off - s.width() / 2.0), maxX);
        return QRect(x, thick + 4, s.width(), s.height());
    }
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
