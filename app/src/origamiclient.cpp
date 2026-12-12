#include "origamiclient.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

static const QString kService = QStringLiteral("io.github.shaddickdev.Origami");
static const QString kPath = QStringLiteral("/io/github/shaddickdev/Origami");
static const QString kInterface = QStringLiteral("io.github.shaddickdev.Origami.Compositor1");
static const QString kDesktop = QStringLiteral("io.github.shaddickdev.Origami.Desktop1");
static const QString kModules = QStringLiteral("io.github.shaddickdev.Origami.Modules1");
static const QString kShells = QStringLiteral("io.github.shaddickdev.Origami.Shells1");

OrigamiClient::State OrigamiClient::parse(const QByteArray &json, bool *ok) {
    State s;
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (ok)
        *ok = doc.isObject();
    const QJsonObject root = doc.object();
    s.compositor = root.value("compositor").toString();
    const auto rect = [](const QJsonObject &o) {
        return QRect(o.value("x").toInt(), o.value("y").toInt(), o.value("width").toInt(), o.value("height").toInt());
    };
    for (const QJsonValue &v : root.value("monitors").toArray()) {
        const QJsonObject o = v.toObject();
        s.monitors.append({o.value("name").toString(), rect(o), o.value("focused").toBool(),
                           o.value("workspace").toString()});
    }
    for (const QJsonValue &v : root.value("workspaces").toArray()) {
        const QJsonObject o = v.toObject();
        s.workspaces.append({o.value("id").toString(), o.value("name").toString(), o.value("monitor").toString(),
                             o.value("windows").toInt(), o.value("active").toBool(), o.value("focused").toBool(),
                             o.value("special").toBool()});
    }
    for (const QJsonValue &v : root.value("windows").toArray()) {
        const QJsonObject o = v.toObject();
        s.windows.append({o.value("id").toString(), o.value("title").toString(), o.value("app_id").toString(),
                          o.value("workspace").toString(), o.value("monitor").toString(), rect(o),
                          o.value("focused").toBool(), o.value("floating").toBool()});
    }
    return s;
}

OrigamiClient::Themes OrigamiClient::parseThemes(const QByteArray &json, bool *ok) {
    Themes t;
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (ok)
        *ok = doc.isObject();
    const QJsonObject root = doc.object();
    t.omarchy = root.value("omarchy").toBool();
    t.current = root.value("current").toString();
    for (const QJsonValue &v : root.value("themes").toArray()) {
        const QJsonObject o = v.toObject();
        Theme theme;
        theme.id = o.value("id").toString();
        theme.name = o.value("name").toString();
        theme.current = o.value("current").toBool();
        theme.light = o.value("light").toBool();
        theme.user = o.value("user").toBool();
        theme.preview = o.value("preview").toString();
        const QJsonObject colors = o.value("colors").toObject();
        for (auto it = colors.begin(); it != colors.end(); ++it) {
            const QColor c = QColor::fromString(it.value().toString());
            if (c.isValid())
                theme.colors.insert(it.key(), c);
        }
        if (!theme.id.isEmpty())
            t.list.append(theme);
    }
    return t;
}

QList<OrigamiClient::Module> OrigamiClient::parseModules(const QByteArray &json, bool *ok) {
    QList<Module> out;
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (ok)
        *ok = doc.isArray();
    for (const QJsonValue &v : doc.array()) {
        const QJsonObject o = v.toObject();
        out.append({o.value("id").toString(), o.value("name").toString(), o.value("description").toString(),
                    o.value("fits").toBool(true), o.value("installed").toBool(), o.value("enabled").toBool()});
    }
    return out;
}

OrigamiClient::Module OrigamiClient::module(const QString &id) const {
    for (const Module &m : m_modules)
        if (m.id == id)
            return m;
    return {};
}

void OrigamiClient::setModules(const QList<Module> &modules) {
    m_modules = modules;
    emit modulesChanged();
}

QSize OrigamiClient::Display::logical() const {
    const int w = int(qRound(width / scale)), h = int(qRound(height / scale));
    return transform % 2 ? QSize(h, w) : QSize(w, h);
}

QString OrigamiClient::Display::mode() const {
    // The listed mode closest to what it runs at now.
    QString best;
    double gap = 1e9;
    for (const QString &m : modes) {
        const QString size = m.section('@', 0, 0);
        const double rate = m.section('@', 1).remove("Hz").toDouble();
        if (size == QStringLiteral("%1x%2").arg(width).arg(height) && qAbs(rate - refresh) < gap) {
            gap = qAbs(rate - refresh);
            best = m;
        }
    }
    return best;
}

QList<OrigamiClient::Display> OrigamiClient::parseDisplays(const QByteArray &json, bool *ok) {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (ok)
        *ok = err.error == QJsonParseError::NoError && doc.isArray();
    QList<Display> out;
    for (const QJsonValue &v : doc.array()) {
        const QJsonObject o = v.toObject();
        Display d;
        d.name = o.value("name").toString();
        d.make = o.value("make").toString();
        d.model = o.value("model").toString();
        d.focused = o.value("focused").toBool();
        d.width = o.value("width").toInt();
        d.height = o.value("height").toInt();
        d.x = o.value("x").toInt();
        d.y = o.value("y").toInt();
        d.transform = o.value("transform").toInt();
        d.refresh = o.value("refreshRate").toDouble();
        d.scale = o.value("scale").toDouble(1);
        for (const QJsonValue &m : o.value("availableModes").toArray())
            if (!d.modes.contains(m.toString()))
                d.modes << m.toString();
        if (!d.name.isEmpty() && d.width > 0 && d.height > 0 && d.scale > 0)
            out << d;
    }
    return out;
}

QList<OrigamiClient::Shell> OrigamiClient::parseShells(const QByteArray &json, bool *ok) {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (ok)
        *ok = err.error == QJsonParseError::NoError && doc.isArray();
    const auto strings = [](const QJsonValue &v) {
        QStringList out;
        for (const QJsonValue &x : v.toArray())
            out << x.toString();
        return out;
    };
    QList<Shell> out;
    for (const QJsonValue &v : doc.array()) {
        const QJsonObject o = v.toObject();
        Shell s;
        s.id = o.value("id").toString();
        s.name = o.value("name").toString();
        s.description = o.value("description").toString();
        s.repo = o.value("repo").toString();
        s.commit = o.value("commit").toString();
        s.licence = o.value("licence").toString();
        s.needs = strings(o.value("needs"));
        s.missing = strings(o.value("missing"));
        s.fits = o.value("fits").toBool(true);
        s.installed = o.value("installed").toBool();
        s.update = o.value("update").toBool();
        s.running = o.value("running").toBool();
        s.atLogin = o.value("at_login").toBool();
        if (!s.id.isEmpty())
            out << s;
    }
    return out;
}

OrigamiClient::Shell OrigamiClient::shell(const QString &id) const {
    for (const Shell &s : m_shells)
        if (s.id == id)
            return s;
    return {};
}

void OrigamiClient::setShells(const QList<Shell> &shells) {
    m_shells = shells;
    emit shellsChanged();
}

void OrigamiClient::setBusyShell(const QString &id) {
    m_busyShell = id;
    emit shellsChanged();
}

void OrigamiClient::setDisplays(const QList<Display> &displays) {
    m_displays = displays;
    emit displaysChanged();
}

void OrigamiClient::setThemes(const Themes &themes) {
    m_themes = themes;
    emit themesChanged();
}

void OrigamiClient::setUptime(qint64 seconds) {
    // Kept as the moment it started, so the app counts on by itself.
    m_boot = QDateTime::currentDateTime().addSecs(-seconds);
    emit bootTimeChanged();
}

void OrigamiClient::setState(const State &state) {
    m_state = state;
    emit stateChanged();
}

void OrigamiClient::setStatus(Status status, const QString &problem) {
    if (status == m_status && problem == m_problem)
        return;
    m_status = status;
    m_problem = problem;
    emit statusChanged();
}

DBusOrigamiClient::DBusOrigamiClient(QObject *parent)
    : OrigamiClient(parent),
      m_watcher(kService, QDBusConnection::sessionBus(), QDBusServiceWatcher::WatchForOwnerChange) {
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        setStatus(Status::Missing, tr("There's no session bus to reach origamid on."));
        return;
    }
    bus.connect(kService, kPath, kInterface, "Changed", this, SLOT(onChanged(QStringList)));
    bus.connect(kService, kPath, kDesktop, "ThemeApplied", this, SLOT(onThemeApplied(QString, bool, QString)));
    bus.connect(kService, kPath, kDesktop, "DisplaysApplied", this, SLOT(onDisplaysApplied(bool, QString)));
    bus.connect(kService, kPath, kShells, "ShellChanged", this, SLOT(onShellChanged(QString, bool, QString, QStringList)));
    bus.connect(kService, kPath, kModules, "ModulesChanged", this, SLOT(refreshModulesSlot()));
    connect(&m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &owner) {
                if (owner.isEmpty())
                    setStatus(Status::Missing, tr("origamid stopped."));
                else
                    connected();
            });
    if (bus.interface()->isServiceRegistered(kService))
        connected();
    else
        setStatus(Status::Missing, tr("origamid isn't running."));
}

void DBusOrigamiClient::refresh() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kInterface, "State");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 3000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError()) {
            setStatus(Status::Missing, reply.error().message());
            return;
        }
        bool ok = false;
        const State s = parse(reply.value().toUtf8(), &ok);
        if (!ok) {
            setStatus(Status::Missing, tr("origamid sent something unreadable."));
            return;
        }
        setState(s);
        setStatus(Status::Ready);
    });
}

void DBusOrigamiClient::connected() {
    refresh();
    refreshThemes();
    refreshModules();
    refreshDisplays();
    refreshShells();
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kDesktop, "Uptime");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 3000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<qulonglong> reply = *w;
        if (!reply.isError())
            setUptime(qint64(reply.value()));
    });
}

void DBusOrigamiClient::refreshThemes() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kDesktop, "Themes");
    // Listing themes runs Omarchy; give it longer than a compositor call.
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 10000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError())
            return;
        bool ok = false;
        const Themes t = parseThemes(reply.value().toUtf8(), &ok);
        if (ok)
            setThemes(t);
    });
}

void DBusOrigamiClient::setTheme(const QString &id) {
    if (!m_applying.isEmpty() || id == m_themes.current)
        return;
    m_applying = id;
    m_applyingFrom = m_themes.current;
    emit themesChanged();
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kDesktop, "SetTheme");
    msg.setArguments({id});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 3000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, id](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            onThemeApplied(id, false, w->error().message());
    });
}

void DBusOrigamiClient::onThemeApplied(const QString &id, bool ok, const QString &error) {
    if (id != m_applying)
        return;
    const QString from = m_applyingFrom;
    m_applying.clear();
    m_applyingFrom.clear();
    emit themeApplied(id, from, ok, error);
    refreshThemes();
}

void DBusOrigamiClient::refreshDisplays() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kDesktop, "Displays");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 10000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError())
            return;
        bool ok = false;
        const auto list = parseDisplays(reply.value().toUtf8(), &ok);
        if (ok)
            setDisplays(list);
    });
}

void DBusOrigamiClient::setDisplay(const QString &name, const QString &what, const QString &value) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kDesktop, "SetDisplay");
    msg.setArguments({name, what, value});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 3000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            onDisplaysApplied(false, w->error().message());
    });
}

void DBusOrigamiClient::arrangeDisplays(const QString &layout) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kDesktop, "ArrangeDisplays");
    msg.setArguments({layout});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 3000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            onDisplaysApplied(false, w->error().message());
    });
}

void DBusOrigamiClient::onDisplaysApplied(bool ok, const QString &error) {
    emit displaysApplied(ok, error);
    refreshDisplays();
}

void DBusOrigamiClient::refreshShells() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kShells, "List");
    // Listing checks packages with pacman: give it a moment.
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 15000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError())
            return;
        bool ok = false;
        const auto list = parseShells(reply.value().toUtf8(), &ok);
        if (ok)
            setShells(list);
    });
}

// Shell calls return at once; ShellChanged says how they went.
static void shellCall(DBusOrigamiClient *client, const QString &method, const QVariantList &args,
                      const std::function<void(const QString &)> &failed) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kShells, method);
    msg.setArguments(args);
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), client);
    QObject::connect(watch, &QDBusPendingCallWatcher::finished, client, [failed](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            failed(w->error().message());
    });
}

void DBusOrigamiClient::installShell(const QString &id, const QStringList &got) {
    if (!busyShell().isEmpty())
        return;
    setBusyShell(id);
    shellCall(this, "Install", {id, got}, [this, id](const QString &e) { onShellChanged(id, false, e, {}); });
}

void DBusOrigamiClient::removeShell(const QString &id) {
    if (!busyShell().isEmpty())
        return;
    setBusyShell(id);
    shellCall(this, "Remove", {id}, [this, id](const QString &e) { onShellChanged(id, false, e, {}); });
}

void DBusOrigamiClient::runShell(const QString &id, bool on) {
    if (!busyShell().isEmpty())
        return;
    setBusyShell(id);
    shellCall(this, on ? "Start" : "Stop", {id}, [this, id](const QString &e) { onShellChanged(id, false, e, {}); });
}

void DBusOrigamiClient::setShellAtLogin(const QString &id, bool on) {
    if (!busyShell().isEmpty())
        return;
    setBusyShell(id);
    shellCall(this, "SetAtLogin", {id, on}, [this, id](const QString &e) { onShellChanged(id, false, e, {}); });
}

void DBusOrigamiClient::shellLeftovers(const QString &id, std::function<void(QStringList)> done) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kShells, "Leftovers");
    msg.setArguments({id});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 15000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [done](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QStringList> reply = *w;
        done(reply.isError() ? QStringList() : reply.value());
    });
}

void DBusOrigamiClient::onShellChanged(const QString &id, bool ok, const QString &error, const QStringList &report) {
    if (busyShell() == id)
        setBusyShell({});
    emit shellDone(id, ok, error, report);
    refreshShells();
}

void DBusOrigamiClient::changePackages(const QStringList &packages, bool install) {
    // Only package names reach pacman, each its own argument after "--".
    static const QRegularExpression name(QStringLiteral("^[A-Za-z0-9@._+][A-Za-z0-9@._+-]*$"));
    for (const QString &p : packages)
        if (!name.match(p).hasMatch()) {
            emit packagesDone(false);
            return;
        }
    QStringList args = {QStringLiteral("--"), QStringLiteral("sudo"), QStringLiteral("pacman")};
    args << (install ? QStringList{"-S", "--needed", "--asdeps"} : QStringList{"-Rns"});
    args << QStringLiteral("--") << packages;
    auto *p = new QProcess(this);
    connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus st) {
        p->deleteLater();
        emit packagesDone(st == QProcess::NormalExit && code == 0);
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            p->deleteLater();
            emit packagesDone(false);
        }
    });
    p->start(QStringLiteral("xdg-terminal-exec"), args);
}

void DBusOrigamiClient::onChanged(const QStringList &) { refresh(); }

void DBusOrigamiClient::refreshModulesSlot() { refreshModules(); }

void DBusOrigamiClient::refreshModules() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kModules, "List");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        bool ok = false;
        if (!reply.isError()) {
            const QList<Module> list = parseModules(reply.value().toUtf8(), &ok);
            if (ok)
                setModules(list);
        }
    });
}

void DBusOrigamiClient::setModule(const QString &id, bool on) {
    if (!m_busyModule.isEmpty())
        return;
    m_busyModule = id;
    emit modulesChanged();
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kModules, on ? "Add" : "Remove");
    msg.setArguments({id});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 20000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, id, on](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        m_busyModule.clear();
        emit moduleDone(id, on, !w->isError(), w->isError() ? w->error().message() : QString());
        refreshModules();
    });
}

void DBusOrigamiClient::syncModules() {
    if (m_status != Status::Ready)
        return;
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kModules, "Sync");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 20000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            setStatus(m_status, w->error().message());
    });
}

void DBusOrigamiClient::call(const QString &method, const QVariantList &args) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kInterface, method);
    msg.setArguments(args);
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 3000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            setStatus(m_status, w->error().message());
    });
}

void DBusOrigamiClient::focusWindow(const QString &id) { call("FocusWindow", {id}); }
void DBusOrigamiClient::focusWorkspace(const QString &id) { call("FocusWorkspace", {id}); }
void DBusOrigamiClient::moveWindow(const QString &window, const QString &workspace) {
    call("MoveWindowToWorkspace", {window, workspace});
}

bool DBusOrigamiClient::start() {
    // An installed origamid, or the one cargo built next to this checkout.
    QString exe = QStandardPaths::findExecutable("origamid");
    const QDir here(QCoreApplication::applicationDirPath());
    for (const QString &rel : {QStringLiteral("origamid"), QStringLiteral("../target/release/origamid"),
                               QStringLiteral("../target/debug/origamid"), QStringLiteral("../../target/release/origamid"),
                               QStringLiteral("../../target/debug/origamid")})
        if (exe.isEmpty() && QFileInfo(here.filePath(rel)).isExecutable())
            exe = here.filePath(rel);
    if (exe.isEmpty()) {
        setStatus(Status::Missing, tr("origamid isn't installed."));
        return false;
    }
    setStatus(Status::Connecting);
    return QProcess::startDetached(exe, {"serve"});
}

DemoOrigamiClient::DemoOrigamiClient(QObject *parent) : OrigamiClient(parent) {
    State s;
    s.compositor = "hyprland";
    s.monitors = {{"DP-1", QRect(0, 0, 2560, 1440), true, "2"}, {"HDMI-A-1", QRect(2560, 180, 1920, 1080), false, "6"}};
    s.workspaces = {{"1", "1", "DP-1", 1, false, false, false}, {"2", "2", "DP-1", 3, true, true, false},
                    {"3", "3", "DP-1", 0, false, false, false}, {"6", "6", "HDMI-A-1", 2, true, false, false},
                    {"7", "7", "HDMI-A-1", 1, false, false, false}};
    s.windows = {{"0xa1", "Notes", "editor", "2", "DP-1", QRect(12, 44, 1390, 1384), true, false},
                 {"0xa2", "Shell", "terminal", "2", "DP-1", QRect(1414, 44, 1134, 686), false, false},
                 {"0xa3", "Music", "player", "2", "DP-1", QRect(1414, 742, 1134, 686), false, false},
                 {"0xa4", "Browser", "browser", "6", "HDMI-A-1", QRect(2572, 222, 1896, 1026), false, false},
                 {"0xa5", "Chat", "chat", "6", "HDMI-A-1", QRect(3200, 400, 700, 600), false, true},
                 {"0xa6", "Files", "files", "1", "DP-1", QRect(12, 44, 2536, 1384), false, false},
                 {"0xa7", "Mail", "mail", "7", "HDMI-A-1", QRect(2572, 222, 1896, 1026), false, false}};
    setState(s);
    // Made-up themes with no pictures: each card shows its palette instead.
    const auto theme = [](const QString &id, const QString &name, bool light, const QStringList &c) {
        Theme t;
        t.id = id;
        t.name = name;
        t.light = light;
        const QStringList keys = {"background", "foreground", "accent", "red", "yellow", "green", "blue", "magenta"};
        for (int i = 0; i < keys.size() && i < c.size(); ++i)
            t.colors.insert(keys[i], QColor(c[i]));
        return t;
    };
    Themes t;
    t.omarchy = true;
    t.current = "ember";
    t.list = {theme("ember", "Ember", false, {"#16130f", "#f2e3cf", "#ff8a3d", "#e5534b", "#f5c451", "#8fbf6a", "#6aa1d8", "#c678dd"}),
              theme("fjord", "Fjord", false, {"#0f1720", "#d9e6f2", "#5ec4ff", "#ef6b73", "#f2c46d", "#7fd1a3", "#5ec4ff", "#b48ead"}),
              theme("paper-moon", "Paper Moon", true, {"#f6f1e7", "#3b3428", "#c2410c", "#b91c1c", "#b7791f", "#4d7c0f", "#1d4ed8", "#a21caf"}),
              theme("moss", "Moss", false, {"#131a14", "#dfe8d5", "#9ccf6a", "#e06c75", "#e5c07b", "#9ccf6a", "#61afef", "#c678dd"}),
              theme("lilac", "Lilac", true, {"#f5f0fa", "#3d3150", "#8b5cf6", "#e11d48", "#d97706", "#059669", "#2563eb", "#c026d3"}),
              theme("neon-tide", "Neon Tide", false, {"#0b0b14", "#e6e6ff", "#ff2fd6", "#ff4f6d", "#ffe156", "#3cffb0", "#2fd0ff", "#ff2fd6"}),
              theme("sandstone", "Sandstone", true, {"#efe6d6", "#433a2e", "#d97b38", "#c2412d", "#c79a2e", "#6f8f3a", "#3f6fa8", "#a1557a"})};
    t.list[0].current = true;
    setThemes(t);
    setModules({{"origami.bar", "Origami bar", "Origami's own bar.", true, false, false},
                {"origami.spotlight", "Spotlight", "Search from Super + Period.", true, false, false},
                {"origami.frames", "Frames", "Gaps, borders and corners on your desktop.", true, false, false},
                {"origami.glass", "Glass", "Glass on your desktop.", true, false, false}});
    setUptime(3 * 86400 + 4 * 3600 + 17 * 60);
    // Two made-up displays: a wide one and a smaller one beside it.
    Display a;
    a.name = "DP-1";
    a.make = "Paper Co";
    a.model = "Fold 27";
    a.focused = true;
    a.width = 2560;
    a.height = 1440;
    a.refresh = 143.99;
    a.modes = {"2560x1440@143.99Hz", "2560x1440@60.00Hz", "1920x1080@143.99Hz", "1920x1080@60.00Hz"};
    Display b;
    b.name = "HDMI-A-1";
    b.make = "Crane";
    b.model = "Sheet 24";
    b.width = 1920;
    b.height = 1080;
    b.refresh = 60;
    b.x = 2560;
    b.y = 180;
    b.modes = {"1920x1080@60.00Hz", "1280x720@60.00Hz"};
    setDisplays({a, b});
    // A made-up shell to show the Shells page with.
    Shell drift;
    drift.id = "drift";
    drift.name = "Drift Island";
    drift.description = "A floating island that grows into media, notifications and quick controls.";
    drift.repo = "https://github.com/example/drift-island";
    drift.commit = "4f1c2b9e7a3d5c8b1e6f0a2d9c7b5e3f1a8d6c4b";
    drift.licence = "GPL-3.0-only";
    drift.needs = {"quickshell", "qt6-websockets", "cliphist"};
    drift.missing = {"qt6-websockets", "cliphist"};
    setShells({drift});
    setStatus(Status::Ready);
}

void DemoOrigamiClient::setModule(const QString &id, bool on) {
    calls << QStringLiteral("setModule %1 %2").arg(id, on ? "on" : "off");
    QList<Module> list = m_modules;
    for (Module &m : list)
        if (m.id == id)
            m.installed = m.enabled = on;
    setModules(list);
    emit moduleDone(id, on, true, {});
}

void DemoOrigamiClient::setTheme(const QString &id) {
    calls << "setTheme " + id;
    const QString from = m_themes.current;
    if (!themesWork) {
        emit themeApplied(id, from, false, tr("Omarchy couldn't apply it."));
        return;
    }
    Themes t = m_themes;
    t.current = id;
    for (Theme &theme : t.list)
        theme.current = theme.id == id;
    setThemes(t);
    emit themeApplied(id, from, true, {});
}

void DemoOrigamiClient::focusWindow(const QString &id) {
    calls << "focusWindow " + id;
    State s = m_state;
    for (Window &w : s.windows)
        w.focused = w.id == id;
    setState(s);
}

void DemoOrigamiClient::focusWorkspace(const QString &id) {
    calls << "focusWorkspace " + id;
    State s = m_state;
    QString monitor;
    for (const Workspace &w : s.workspaces)
        if (w.id == id)
            monitor = w.monitor;
    for (Workspace &w : s.workspaces)
        if (w.monitor == monitor)
            w.active = w.focused = w.id == id;
    for (Monitor &m : s.monitors)
        if (m.name == monitor)
            m.workspace = id;
    setState(s);
}

void DemoOrigamiClient::moveWindow(const QString &window, const QString &workspace) {
    calls << "moveWindow " + window + " " + workspace;
    State s = m_state;
    for (Window &w : s.windows)
        if (w.id == window)
            w.workspace = workspace;
    setState(s);
}

void DemoOrigamiClient::setDisplay(const QString &name, const QString &what, const QString &value) {
    calls << QStringLiteral("setDisplay %1 %2 %3").arg(name, what, value);
    QList<Display> list = displays();
    for (Display &d : list) {
        if (d.name != name)
            continue;
        if (what == "mode") {
            d.width = value.section('x', 0, 0).toInt();
            d.height = value.section('x', 1).section('@', 0, 0).toInt();
            d.refresh = value.section('@', 1).remove("Hz").toDouble();
        } else if (what == "scale") {
            d.scale = value.toDouble();
        } else if (what == "rotation") {
            d.transform = value.toInt() / 90;
        }
    }
    setDisplays(list);
    emit displaysApplied(true, {});
}

void DemoOrigamiClient::arrangeDisplays(const QString &layout) {
    calls << "arrangeDisplays " + layout;
    QList<Display> list = displays();
    for (const QString &place : layout.split(' ', Qt::SkipEmptyParts))
        for (Display &d : list)
            if (d.name == place.section('=', 0, 0)) {
                d.x = place.section('=', 1).section('x', 0, 0).toInt();
                d.y = place.section('=', 1).section('x', 1).toInt();
            }
    setDisplays(list);
    emit displaysApplied(true, {});
}

void DemoOrigamiClient::installShell(const QString &id, const QStringList &got) {
    calls << QStringLiteral("installShell %1 %2").arg(id, got.join(','));
    QList<Shell> list = shells();
    for (Shell &s : list)
        if (s.id == id) {
            if (!s.missing.isEmpty()) {
                emit shellDone(id, false, s.name + " needs these packages first: " + s.missing.join(' '), {});
                return;
            }
            s.installed = true;
        }
    setShells(list);
    emit shellDone(id, true, {}, {"installed " + id});
}

void DemoOrigamiClient::removeShell(const QString &id) {
    calls << "removeShell " + id;
    QList<Shell> list = shells();
    for (Shell &s : list)
        if (s.id == id)
            s.installed = s.running = s.atLogin = false;
    setShells(list);
    emit shellDone(id, true, {}, {"removed " + id});
}

void DemoOrigamiClient::runShell(const QString &id, bool on) {
    calls << QStringLiteral("runShell %1 %2").arg(id, on ? "on" : "off");
    QList<Shell> list = shells();
    for (Shell &s : list)
        if (s.id == id)
            s.running = on;
    setShells(list);
    emit shellDone(id, true, {}, {});
}

void DemoOrigamiClient::setShellAtLogin(const QString &id, bool on) {
    calls << QStringLiteral("setShellAtLogin %1 %2").arg(id, on ? "on" : "off");
    QList<Shell> list = shells();
    for (Shell &s : list)
        if (s.id == id)
            s.atLogin = on;
    setShells(list);
    emit shellDone(id, true, {}, {});
}

void DemoOrigamiClient::shellLeftovers(const QString &id, std::function<void(QStringList)> done) {
    calls << "shellLeftovers " + id;
    done({"cliphist"});
}

void DemoOrigamiClient::changePackages(const QStringList &packages, bool install) {
    calls << QStringLiteral("changePackages %1 %2").arg(install ? "install" : "remove", packages.join(','));
    if (install) {
        QList<Shell> list = shells();
        for (Shell &s : list)
            for (const QString &p : packages)
                s.missing.removeAll(p);
        setShells(list);
    }
    emit packagesDone(true);
}
