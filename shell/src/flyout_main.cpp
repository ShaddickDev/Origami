// origami-flyout: the flyout picker, waiting in the background so it opens
// at once on its key (Super+P). Started by the origami.flyout
// module; `origami-flyout --preview` shows it in a normal window.

#include <QApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QTimer>

#include "flyoutview.h"
#include "flyoutwindow.h"
#include "hotkey.h"
#include "origamiclient.h"
#include "settings.h"
#include "style.h"
#include "theme.h"
#include "translator.h"

static const QString kName = QStringLiteral("io.github.shaddickdev.Origami.Flyout");
static const QString kPath = QStringLiteral("/io/github/shaddickdev/Origami/Flyout");

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("origami-flyout");
    app.setDesktopFileName("origami");
    QApplication::setStyle("Fusion");

    const bool preview = app.arguments().contains("--preview") || qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!preview && bus.isConnected() && bus.interface() && bus.interface()->isServiceRegistered(kName)) {
        // Already running: a second start just opens it.
        bus.call(QDBusMessage::createMethodCall(kName, kPath, "io.github.shaddickdev.Origami.Flyout1", "Show")
                 << QStringLiteral("themes"));
        return 0;
    }
    app.setQuitOnLastWindowClosed(preview);

    Translator translator;
    app.installTranslator(&translator);
    Theme theme;
    Settings settings;
    settings.follow();
    Style::get().install(&theme, &settings);

    OrigamiClient *client = preview || qEnvironmentVariableIsSet("ORIGAMI_DEMO")
                                ? static_cast<OrigamiClient *>(new DemoOrigamiClient(&app))
                                : static_cast<OrigamiClient *>(new DBusOrigamiClient(&app));
    auto *view = new FlyoutView(client);
    FlyoutWindow window(view, client, &settings, !preview);
    QObject::connect(&theme, &Theme::changed, client, &OrigamiClient::refreshThemes);

    if (preview) {
        window.resize(1280, 760);
        window.Show(qEnvironmentVariable("ORIGAMI_FLYOUT_TAB", "themes"));
        if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
            const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
            if (size.size() == 2)
                window.resize(size[0].toInt(), size[1].toInt());
            QTimer::singleShot(2000, &window, [&window, shot] {
                window.grab().save(shot);
                QCoreApplication::quit();
            });
        }
        return app.exec();
    }

    // Register object before acquiring the bus name so early calls never hit UnknownObject.
    bus.registerObject(kPath, &window, QDBusConnection::ExportScriptableSlots);
    if (bus.isConnected() && !bus.registerService(kName)) {
        bus.call(QDBusMessage::createMethodCall(kName, kPath, "io.github.shaddickdev.Origami.Flyout1", "Show")
                 << QStringLiteral("themes"));
        return 0;
    }
    Hotkey::installQuitSignals();
    // Start origamid if it isn't running yet, so themes and wallpapers are ready on first open.
    QObject::connect(client, &OrigamiClient::statusChanged, client, [client] {
        static bool tried = false;
        if (client->status() == OrigamiClient::Status::Missing && !tried) {
            tried = true;
            client->start();
        }
    });
    if (client->status() == OrigamiClient::Status::Missing)
        client->start();

    // Super+P (or the user's rebound key), unless something else has it.
    int keyMask = 64;
    QString keyName = QStringLiteral("P");
    const QString keyCombo = settings.text("keys.flyout").trimmed();
    if (!keyCombo.isEmpty())
        Hotkey::parseKeys(keyCombo, &keyMask, &keyName);
    else
        keyName.clear();
    Hotkey key(keyCombo, keyMask, keyName,
               QStringLiteral("busctl --user call %1 %2 io.github.shaddickdev.Origami.Flyout1 Toggle").arg(kName, kPath),
               QStringLiteral("Origami flyout picker"));
    QObject::connect(&settings, &Settings::changed, &window, [&settings, &key](const QString &k) {
        if (k == "keys.flyout")
            key.rebind(settings.text(k));
    });
    QObject::connect(&key, &Hotkey::stateChanged, &window, [&key, &window] {
        switch (key.state()) {
        case Hotkey::State::Bound:
            window.setKeyStatus("bound");
            break;
        case Hotkey::State::Taken:
            window.setKeyStatus("taken:" + key.takenBy());
            break;
        case Hotkey::State::NoHyprland:
            window.setKeyStatus("none");
            break;
        case Hotkey::State::Waiting:
            window.setKeyStatus({});
            break;
        }
    });
    key.start();
    return app.exec();
}
