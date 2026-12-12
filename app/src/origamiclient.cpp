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
#include <QStandardPaths>

static const QString kService = QStringLiteral("io.github.shaddickdev.Origami");
static const QString kPath = QStringLiteral("/io/github/shaddickdev/Origami");
static const QString kInterface = QStringLiteral("io.github.shaddickdev.Origami.Compositor1");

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
    connect(&m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &owner) {
                if (owner.isEmpty())
                    setStatus(Status::Missing, tr("origamid stopped."));
                else
                    refresh();
            });
    if (bus.interface()->isServiceRegistered(kService))
        refresh();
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

void DBusOrigamiClient::onChanged(const QStringList &) { refresh(); }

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
    setStatus(Status::Ready);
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
