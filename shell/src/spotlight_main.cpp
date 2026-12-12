// origami-spotlight: Origami's Spotlight, waiting in the background so it
// opens at once on its key (Super+Period). Started by the origami.spotlight
// module; `origami-spotlight --preview` shows it in a normal window.

#include <QApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QIcon>
#include <QKeySequence>
#include <QProcess>
#include <QShortcut>
#include <QTimer>

#include "hotkey.h"
#include "origamiclient.h"
#include "search.h"
#include "settings.h"
#include "spotlightview.h"
#include "spotlightwindow.h"
#include "style.h"
#include "theme.h"
#include "translator.h"

static const QString kName = QStringLiteral("io.github.shaddickdev.Origami.Spotlight");
static const QString kPath = QStringLiteral("/io/github/shaddickdev/Origami/Spotlight");

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("origami-spotlight");
    app.setDesktopFileName("origami");
    QApplication::setStyle("Fusion");

    const bool preview = app.arguments().contains("--preview") || qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!preview && bus.isConnected() && bus.interface() && bus.interface()->isServiceRegistered(kName)) {
        // Already running: a second start just opens it.
        bus.call(QDBusMessage::createMethodCall(kName, kPath, "io.github.shaddickdev.Origami.Spotlight1", "Show") << QString());
        return 0;
    }
    app.setQuitOnLastWindowClosed(preview);

    // Icons come from the desktop's icon theme; when Qt has none, ask GNOME's
    // setting, which Omarchy sets.
    if (QIcon::themeName().isEmpty() || QIcon::themeName() == "hicolor") {
        QProcess gs;
        gs.start("gsettings", {"get", "org.gnome.desktop.interface", "icon-theme"});
        if (gs.waitForFinished(1500)) {
            const QString name = QString::fromUtf8(gs.readAllStandardOutput()).trimmed().remove('\'');
            if (!name.isEmpty())
                QIcon::setThemeName(name);
        }
    }

    Translator translator;
    app.installTranslator(&translator);
    Theme theme;
    Settings settings;
    settings.follow();
    Style::get().install(&theme, &settings);

    OrigamiClient *client = preview || qEnvironmentVariableIsSet("ORIGAMI_DEMO")
                                ? static_cast<OrigamiClient *>(new DemoOrigamiClient(&app))
                                : static_cast<OrigamiClient *>(new DBusOrigamiClient(&app));
    Catalog catalog;
    Search search(&catalog, client, &settings);
    Runner runner;
    auto *view = new SpotlightView(&search, client, &runner);
    SpotlightWindow window(view, client, &settings, !preview);
    QObject::connect(&theme, &Theme::changed, client, &OrigamiClient::refreshThemes);

    if (preview) {
        window.resize(1280, 760);
        window.Show(qEnvironmentVariable("ORIGAMI_SPOTLIGHT_QUERY"));
        // For screenshots: the actions panel open on the first result.
        if (qEnvironmentVariableIsSet("ORIGAMI_SPOTLIGHT_ACTIONS"))
            view->setActionsOpen(true);
        if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
            const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
            if (size.size() == 2)
                window.resize(size[0].toInt(), size[1].toInt());
            const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
            QTimer::singleShot(800 + delay, &window, [&window, shot] {
                window.grab().save(shot);
                QCoreApplication::quit();
            });
        }
        return app.exec();
    }

    // Register object before acquiring the bus name so early calls never hit UnknownObject.
    bus.registerObject(kPath, &window, QDBusConnection::ExportScriptableSlots);
    if (bus.isConnected() && !bus.registerService(kName)) {
        bus.call(QDBusMessage::createMethodCall(kName, kPath, "io.github.shaddickdev.Origami.Spotlight1", "Show") << QString());
        return 0;
    }
    Hotkey::installQuitSignals();
    // Start origamid if it isn't running yet, so frames and themes are ready on first open.
    QObject::connect(client, &OrigamiClient::statusChanged, client, [client] {
        static bool tried = false;
        if (client->status() == OrigamiClient::Status::Missing && !tried) {
            tried = true;
            client->start();
        }
    });
    if (client->status() == OrigamiClient::Status::Missing)
        client->start();

    // Super+Period (or the user's rebound key), unless Omarchy has it.
    int keyMask = 64, tapMask = 64;
    QString keyName = QStringLiteral("PERIOD"), tapName = QStringLiteral("Super_L");
    const QString keyCombo = settings.text("keys.spotlight").trimmed();
    const QString tapCombo = settings.text("keys.spotlightTap").trimmed();
    if (!keyCombo.isEmpty())
        Hotkey::parseKeys(keyCombo, &keyMask, &keyName);
    else
        keyName.clear();
    if (!tapCombo.isEmpty())
        Hotkey::parseKeys(tapCombo, &tapMask, &tapName);
    else
        tapName.clear();
    Hotkey key(keyCombo, keyMask, keyName,
               QStringLiteral("busctl --user call %1 %2 io.github.shaddickdev.Origami.Spotlight1 Toggle").arg(kName, kPath),
               QStringLiteral("Origami Spotlight"));
    // A tap of the left Super key on its own opens it too, as a Start key
    // does, unless something else uses Super_L. Super + any other key is
    // untouched: Hyprland skips a release binding once another key was
    // pressed during the hold.
    Hotkey tap(tapCombo, tapMask, tapName,
               QStringLiteral("busctl --user call %1 %2 io.github.shaddickdev.Origami.Spotlight1 Toggle").arg(kName, kPath),
               QStringLiteral("Origami Spotlight (tap Super)"), true);
    QObject::connect(&settings, &Settings::changed, &window, [&settings, &key, &tap](const QString &k) {
        if (k == "keys.spotlight")
            key.rebind(settings.text(k));
        else if (k == "keys.spotlightTap")
            tap.rebind(settings.text(k));
    });
    const auto updateKeyStatus = [&key, &tap, &window] {
        if (key.state() == Hotkey::State::Bound || tap.state() == Hotkey::State::Bound) {
            window.setKeyStatus("bound");
        } else if (key.state() == Hotkey::State::Taken || tap.state() == Hotkey::State::Taken) {
            const QString owner = !tap.takenBy().isEmpty() ? tap.takenBy() : key.takenBy();
            window.setKeyStatus("taken:" + owner);
        } else if (key.state() == Hotkey::State::NoHyprland && tap.state() == Hotkey::State::NoHyprland) {
            window.setKeyStatus("none");
        } else {
            window.setKeyStatus({});
        }
    };
    QObject::connect(&key, &Hotkey::stateChanged, &window, updateKeyStatus);
    QObject::connect(&tap, &Hotkey::stateChanged, &window, updateKeyStatus);
    key.start();
    tap.start();
    return app.exec();
}
