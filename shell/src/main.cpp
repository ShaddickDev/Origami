// origami-bar: Origami's own bar. Started by the origami.bar module (at login,
// and when the module is turned on) and stopped when it's turned off.
// `origami-bar --preview` shows it in a normal window instead.

#include <QApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QKeySequence>
#include <QPainter>
#include <QShortcut>
#include <QTemporaryDir>
#include <QTimer>

#include "barview.h"
#include "barwindows.h"
#include "origamiclient.h"
#include "settings.h"
#include "style.h"
#include "theme.h"
#include "translator.h"

namespace {

// A screen-sized stand-in, with the bar where it would be.
class Preview : public QWidget {
public:
    Preview(OrigamiClient *client, Settings *settings) : m_settings(settings) {
        setWindowTitle(QStringLiteral("Origami bar preview"));
        m_bar = new BarView(client, settings, QStringLiteral("DP-1"), this);
        connect(m_bar, &BarView::shapeChanged, this, [this] { place(); });
        resize(1280, 720);
    }

protected:
    void resizeEvent(QResizeEvent *) override { place(); }
    void paintEvent(QPaintEvent *) override {
        const Style &st = Style::get();
        QPainter p(this);
        QLinearGradient wall(0, 0, width(), height());
        wall.setColorAt(0, Style::mix(st.ground(), st.spectrum(4), 0.45));
        wall.setColorAt(1, Style::mix(st.ground(), st.spectrum(5), 0.45));
        p.fillRect(rect(), wall);
    }

private:
    void place() {
        const QSize s = m_bar->wanted(size());
        const QString e = m_bar->edge();
        QPoint at(0, 0);
        if (e == "bottom")
            at.setY(height() - s.height());
        if (e == "right")
            at.setX(width() - s.width());
        if (m_bar->barStyle() == "island") {
            if (m_bar->vertical())
                at.setY((height() - s.height()) / 2);
            else
                at.setX((width() - s.width()) / 2);
        }
        m_bar->setGeometry(QRect(at, s));
    }

    Settings *m_settings;
    BarView *m_bar;
};

} // namespace

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("origami-bar");
    app.setDesktopFileName("origami");
    app.setQuitOnLastWindowClosed(false);

    Translator translator;
    app.installTranslator(&translator);
    Theme theme;

    const bool preview = app.arguments().contains("--preview") || qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    // The preview plays with a copy of the settings, never the real file.
    QTemporaryDir scratch;
    Settings real;
    Settings *settings = &real;
    Settings copy(scratch.filePath("settings.json"));
    if (preview) {
        for (const Settings::Spec &s : Settings::specs())
            copy.set(s.key, real.value(s.key));
        settings = &copy;
    } else {
        real.follow();
    }
    Style::get().install(&theme, settings);

    OrigamiClient *client = qEnvironmentVariableIsSet("ORIGAMI_DEMO") || preview
                                ? static_cast<OrigamiClient *>(new DemoOrigamiClient(&app))
                                : static_cast<OrigamiClient *>(new DBusOrigamiClient(&app));

    if (preview) {
        app.setQuitOnLastWindowClosed(true);
        auto *window = new Preview(client, settings);
        const auto key = [&](const QString &seq, auto slot) {
            QObject::connect(new QShortcut(QKeySequence(seq), window), &QShortcut::activated, window, slot);
        };
        // 1 2 3 pick the shape; arrows pick the edge; A tucks it away; G glass.
        key("1", [settings] { settings->set("bar.style", "strip"); });
        key("2", [settings] { settings->set("bar.style", "island"); });
        key("3", [settings] { settings->set("bar.style", "floating"); });
        key("Up", [settings] { settings->set("bar.position", "top"); });
        key("Down", [settings] { settings->set("bar.position", "bottom"); });
        key("Left", [settings] { settings->set("bar.position", "left"); });
        key("Right", [settings] { settings->set("bar.position", "right"); });
        key("A", [settings] { settings->set("bar.autohide", !settings->boolValue("bar.autohide")); });
        key("G", [settings] { settings->set("glass.enabled", !settings->boolValue("glass.enabled")); });
        key("Q", [] { QCoreApplication::quit(); });
        window->show();
        if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
            const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
            if (size.size() == 2)
                window->resize(size[0].toInt(), size[1].toInt());
            const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
            for (int i = 0; i < keys.size(); ++i)
                QTimer::singleShot(800 + i * 300, window, [window, k = QKeySequence(keys[i])] {
                    for (QShortcut *s : window->findChildren<QShortcut *>())
                        if (s->key() == k) {
                            emit s->activated();
                            break;
                        }
                });
            const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
            QTimer::singleShot(800 + keys.size() * 300 + delay, window, [window, shot] {
                window->grab().save(shot);
                QCoreApplication::quit();
            });
        }
        return app.exec();
    }

    // One bar per session: a second one leaves quietly.
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected() && !bus.registerService(QStringLiteral("io.github.shaddickdev.Origami.Bar"))) {
        qInfo("origami-bar is already running");
        return 0;
    }
    BarWindows bars(client, settings);
    bus.registerObject(QStringLiteral("/io/github/shaddickdev/Origami/Bar"), &bars, QDBusConnection::ExportScriptableSlots);
    // The bar needs origamid for workspaces: start it when it isn't running.
    QObject::connect(client, &OrigamiClient::statusChanged, client, [client] {
        static bool tried = false;
        if (client->status() == OrigamiClient::Status::Missing && !tried) {
            tried = true;
            client->start();
        }
    });
    if (client->status() == OrigamiClient::Status::Missing)
        client->start();
    bars.start();
    return app.exec();
}
