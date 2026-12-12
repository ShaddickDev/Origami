// Origami: fold your desktop into shape. The app is C++ only (Qt Widgets,
// every control drawn by hand); origamid does the work behind it.

#include <QApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QIcon>
#include <QKeySequence>
#include <QShortcut>
#include <QTimer>

#include "mainwindow.h"
#include "origamiclient.h"
#include "settings.h"
#include "style.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("origami");
    app.setApplicationDisplayName("Origami");
    app.setApplicationVersion("0.1.0");
    // Matches the window to origami.desktop, so the compositor (Wayland app
    // id) and the launcher pick up the installed icon.
    app.setDesktopFileName("origami");
    app.setWindowIcon(QIcon::fromTheme("origami", QIcon(":/origami.svg")));
    QApplication::setStyle("Fusion");

    // Installed before anything is translated; the pages are rebuilt when the
    // Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    // One Origami at a time: a second start turns the first to its page.
    const int pageAt = int(app.arguments().indexOf("--page"));
    const QString page = pageAt > 0 ? app.arguments().value(pageAt + 1) : QString();
    const bool look = qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString name = QStringLiteral("io.github.shaddickdev.Origami.App");
    const QString path = QStringLiteral("/io/github/shaddickdev/Origami/App");
    if (!look && bus.isConnected() && !bus.registerService(name)) {
        bus.call(QDBusMessage::createMethodCall(name, path, "io.github.shaddickdev.Origami.App1", "ShowPage") << page);
        return 0;
    }

    Theme theme;
    Settings settings;
    Style::get().install(&theme, &settings);

    // ORIGAMI_DEMO shows made-up monitors and windows instead of the real ones.
    OrigamiClient *client = qEnvironmentVariableIsSet("ORIGAMI_DEMO")
                                ? static_cast<OrigamiClient *>(new DemoOrigamiClient(&app))
                                : static_cast<OrigamiClient *>(new DBusOrigamiClient(&app));

    // A theme switched from anywhere (Omarchy's switcher too) moves the shelf.
    QObject::connect(&theme, &Theme::changed, client, &OrigamiClient::refreshThemes);

    MainWindow window(&settings, client);
    QObject::connect(&translator, &Translator::changed, &window, &MainWindow::retranslate);
    window.show();
    if (!page.isEmpty())
        window.ShowPage(page);
    if (!look && bus.isConnected())
        bus.registerObject(path, &window, QDBusConnection::ExportScriptableSlots);

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (size.size() == 2)
            window.resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&window, key = QKeySequence(keys[i])] {
                for (QShortcut *s : window.findChildren<QShortcut *>())
                    if (s->isEnabled() && s->key() == key) {
                        emit s->activated();
                        break;
                    }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&window, shot] {
            window.grab().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
