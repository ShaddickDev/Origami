// Origami: fold your desktop into shape. The app is C++ only (Qt Widgets,
// every control drawn by hand); origamid does the work behind it.

#include <QApplication>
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

#ifdef ORIGAMI_DEV_BUILD
#include <csignal>
#endif

#include "mainwindow.h"
#include "disabled.h"
#include "origamiclient.h"
#include "settings.h"
#include "style.h"
#include "theme.h"
#include "translator.h"

#ifdef ORIGAMI_DEV_BUILD
// Remove any older origami-dev instances so only the most recent one stays alive.
static void replaceOlderDevInstances(QDBusConnection &bus, const QString &serviceName) {
    QSet<qint64> pids;
    const qint64 selfPid = QCoreApplication::applicationPid();

    if (bus.isConnected() && bus.interface()) {
        const QDBusReply<uint> ownerPid = bus.interface()->servicePid(serviceName);
        if (ownerPid.isValid() && qint64(ownerPid.value()) > 1 && qint64(ownerPid.value()) != selfPid)
            pids.insert(qint64(ownerPid.value()));
    }

    QDir proc(QStringLiteral("/proc"));
    for (const QString &entry : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool ok = false;
        const qint64 pid = entry.toLongLong(&ok);
        if (!ok || pid <= 1 || pid == selfPid)
            continue;
        bool match = false;
        QFile commFile(QStringLiteral("/proc/%1/comm").arg(pid));
        if (commFile.open(QIODevice::ReadOnly)) {
            if (QString::fromUtf8(commFile.readAll()).trimmed() == QLatin1String("origami-dev"))
                match = true;
        }
        if (!match) {
            const QString exe = QFileInfo(QStringLiteral("/proc/%1/exe").arg(pid)).symLinkTarget();
            const QString base = QFileInfo(exe).fileName();
            if (base == QLatin1String("origami-dev") || base.startsWith(QLatin1String("origami-dev ")))
                match = true;
        }
        if (match)
            pids.insert(pid);
    }

    if (pids.isEmpty())
        return;

    for (qint64 pid : pids)
        ::kill(pid_t(pid), SIGTERM);

    QElapsedTimer wait;
    wait.start();
    while (wait.elapsed() < 2000) {
        bool anyAlive = false;
        for (qint64 pid : pids) {
            if (::kill(pid_t(pid), 0) == 0) {
                anyAlive = true;
                break;
            }
        }
        const bool nameFree = !bus.isConnected() || !bus.interface()
                              || !bus.interface()->isServiceRegistered(serviceName);
        if (!anyAlive && nameFree)
            return;
        QThread::msleep(40);
    }

    for (qint64 pid : pids) {
        if (::kill(pid_t(pid), 0) == 0)
            ::kill(pid_t(pid), SIGKILL);
    }
    QElapsedTimer killWait;
    killWait.start();
    while (killWait.elapsed() < 500) {
        if (!bus.isConnected() || !bus.interface() || !bus.interface()->isServiceRegistered(serviceName))
            break;
        QThread::msleep(25);
    }
}
#endif

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
#ifdef ORIGAMI_DEV_BUILD
    app.setApplicationName("origami-dev");
    app.setApplicationDisplayName("Origami Dev");
    app.setApplicationVersion("0.1.2-dev");
    app.setDesktopFileName("origami-dev");
#else
    app.setApplicationName("origami");
    app.setApplicationDisplayName("Origami");
    app.setApplicationVersion("0.1.2");
    // Matches the window to origami.desktop, so the compositor (Wayland app
    // id) and the launcher pick up the installed icon.
    app.setDesktopFileName("origami");
#endif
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
#ifdef ORIGAMI_DEV_BUILD
    const QString name = QStringLiteral("io.github.shaddickdev.Origami.Dev.App");
    const QString path = QStringLiteral("/io/github/shaddickdev/Origami/App");
    if (!look && !qEnvironmentVariableIsSet("ORIGAMI_DEMO")) {
        replaceOlderDevInstances(bus, name);
        if (bus.isConnected())
            bus.registerService(name);
    }
#else
    const QString name = QStringLiteral("io.github.shaddickdev.Origami.App");
    const QString path = QStringLiteral("/io/github/shaddickdev/Origami/App");
    if (!look && bus.isConnected() && !bus.registerService(name)) {
        bus.call(QDBusMessage::createMethodCall(name, path, "io.github.shaddickdev.Origami.App1", "ShowPage") << page);
        return 0;
    }
#endif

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
    window.show();
#ifdef ORIGAMI_DEV_BUILD
    if (live && bus.isConnected()) {
        const auto checkRelease = [bus] {
            bus.call(QDBusMessage::createMethodCall("io.github.shaddickdev.Origami",
                "/io/github/shaddickdev/Origami", "io.github.shaddickdev.Origami.Ai1",
                "CheckReleaseUpdate"), QDBus::NoBlock);
        };
        auto *timer = new QTimer(&app);
        QObject::connect(timer, &QTimer::timeout, &app, checkRelease);
        timer->start(30 * 60 * 1000);
        QTimer::singleShot(3000, &app, checkRelease);
    }
#endif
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
