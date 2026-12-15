// Origami: fold your desktop into shape. The app is C++ only (Qt Widgets,
// every control drawn by hand); origamid does the work behind it.

#include <QApplication>
#include <QWindow>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDir>
#include <QElapsedTimer>
#include <QIcon>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSet>
#include <QStandardPaths>
#include <QKeySequence>
#include <QShortcut>
#include <QThread>
#include <QTimer>


#include "mainwindow.h"
#include "disabled.h"
#include "origamiclient.h"
#include "settings.h"
#include "style.h"
#include "theme.h"
#include "translator.h"


int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("origami");
    app.setApplicationDisplayName("Origami");
    app.setApplicationVersion("0.1.2");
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

    const bool live = !look && !qEnvironmentVariableIsSet("ORIGAMI_DEMO");
    const QString state = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation);
    const QString marker = state + "/origami/disabled.json";
    const QString daemon = QCoreApplication::applicationDirPath() + "/origamid";
    const auto setSession = [&](QWidget *owner, bool enable, Settings *pending = nullptr) {
        if (!enable) {
            QMessageBox confirm(owner);
            confirm.setWindowTitle("Origami");
            confirm.setText(QObject::tr("Disable Origami?"));
            confirm.setInformativeText(QObject::tr("Stop the background service, turn off all modules and close Origami. Reopen it to enable your setup or choose Advanced to remove it."));
            auto *action = confirm.addButton(QObject::tr("Kill Origami"), QMessageBox::AcceptRole);
            confirm.setDefaultButton(confirm.addButton(QMessageBox::Cancel));
            confirm.exec();
            if (confirm.clickedButton() != action)
                return false;
        }
        if (pending && !pending->flush())
            return false;
        QProcess command;
        command.start(QFileInfo::exists(daemon) ? daemon : QStringLiteral("origamid"),
                      {"session", enable ? "enable" : "disable"});
        if (!command.waitForFinished(-1) || command.exitStatus() != QProcess::NormalExit || command.exitCode()) {
            QString error = QString::fromUtf8(command.readAllStandardError()).trimmed();
            QMessageBox::critical(owner, "Origami", error.isEmpty() ? command.errorString() : error);
            return false;
        }
        return true;
    };
    Theme theme;
    Settings settings;
    Style::get().install(&theme, &settings);
    if (live && QFileInfo::exists(marker)) {
        DisabledDialog disabled(page == "advanced");
        if (disabled.exec() != QDialog::Accepted || !setSession(nullptr, true))
            return 0;
    }

    // ORIGAMI_DEMO shows made-up monitors and windows instead of the real ones.
    OrigamiClient *client = qEnvironmentVariableIsSet("ORIGAMI_DEMO")
                                ? static_cast<OrigamiClient *>(new DemoOrigamiClient(&app))
                                : static_cast<OrigamiClient *>(new DBusOrigamiClient(&app));


    // Source builds and minimal sessions may lack a D-Bus activation file.
    if (live) {
        QObject::connect(client, &OrigamiClient::statusChanged, client, [client, marker, tried = false]() mutable {
            if (client->status() == OrigamiClient::Status::Ready)
                tried = false;
            else if (!tried && client->status() == OrigamiClient::Status::Missing && !QFileInfo::exists(marker)) {
                tried = true;
                client->start();
            }
        });
    }

    // A theme switched from anywhere (Omarchy's switcher too) moves the shelf.
    QObject::connect(&theme, &Theme::changed, client, &OrigamiClient::refreshThemes);

    MainWindow window(&settings, client);
    QObject::connect(&translator, &Translator::changed, &window, &MainWindow::retranslate);
    QObject::connect(&window, &MainWindow::disableRequested, &window, [&] {
        if (!live || !setSession(&window, false, &settings))
            return;
        auto msg = QDBusMessage::createMethodCall("io.github.shaddickdev.Origami",
            "/io/github/shaddickdev/Origami", "io.github.shaddickdev.Origami.Modules1", "QuitIfDisabled");
        msg.setAutoStartService(false);
        bus.call(msg, QDBus::Block, 1500);
        app.quit();
    });
    if (!look && bus.isConnected()) {
        bus.registerObject(path, &window, QDBusConnection::ExportScriptableSlots);
        // Only the focused instance offers a local Spotlight context.
        QObject::connect(&app, &QApplication::focusWindowChanged, &window, [bus, &window](QWindow *focus) mutable {
            const QString context = QStringLiteral("io.github.shaddickdev.Origami.SpotlightContext");
            if (focus && focus == window.windowHandle())
                bus.registerService(context);
            else
                bus.unregisterService(context);
        });
    }

    window.show();
    if (!page.isEmpty())
        window.ShowPage(page);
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
