#include "hotkey.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QProcess>
#include <QSocketNotifier>
#include <QStandardPaths>

#include <csignal>
#include <sys/socket.h>
#include <unistd.h>

namespace {
int g_quitPipe[2] = {-1, -1};

void handleQuitSignal(int) {
    char b = 1;
    if (g_quitPipe[0] >= 0) {
        const ssize_t ignored = ::write(g_quitPipe[0], &b, sizeof(b));
        (void)ignored;
    }
}
} // namespace

void Hotkey::installQuitSignals() {
    if (g_quitPipe[0] >= 0)
        return;
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, g_quitPipe) != 0)
        return;
    auto *notifier = new QSocketNotifier(g_quitPipe[1], QSocketNotifier::Read, qApp);
    QObject::connect(notifier, &QSocketNotifier::activated, qApp, [notifier] {
        notifier->setEnabled(false);
        char buf[16];
        while (::read(g_quitPipe[1], buf, sizeof(buf)) > 0) {}
        QCoreApplication::quit();
    });
    struct sigaction sa {};
    sa.sa_handler = handleQuitSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
}

Hotkey::Hotkey(const QString &keys, int modmask, const QString &key, const QString &command, const QString &description,
               bool release, QObject *parent)
    : QObject(parent), m_keys(keys), m_key(key), m_command(command), m_description(description), m_modmask(modmask),
      m_release(release) {
    m_retry.setSingleShot(true);
    m_retry.setInterval(3000);
    connect(&m_retry, &QTimer::timeout, this, &Hotkey::listen);
    connect(&m_events, &QLocalSocket::readyRead, this, [this] {
        m_buffer += m_events.readAll();
        // Events arrive in pieces; only a whole configreloaded line counts.
        for (int nl; (nl = m_buffer.indexOf('\n')) >= 0;) {
            const QByteArray line = m_buffer.left(nl);
            m_buffer.remove(0, nl + 1);
            if (line.startsWith("configreloaded>>"))
                bind();
        }
    });
    connect(&m_events, &QLocalSocket::disconnected, this, [this] { m_retry.start(); });
    connect(&m_events, &QLocalSocket::errorOccurred, this, [this] { m_retry.start(); });
}

Hotkey::~Hotkey() {
    if (m_bound)
        QProcess::execute("hyprctl", {"eval", unbindLua(m_keys)});
}

bool Hotkey::parseKeys(const QString &keys, int *modmask, QString *key) {
    const QStringList parts = keys.split('+', Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return false;
    int mask = 0;
    for (int i = 0; i < parts.size() - 1; ++i) {
        const QString p = parts[i].trimmed().toUpper();
        if (p == "SUPER" || p == "WIN" || p == "LOGO" || p == "MOD4" || p == "META")
            mask |= 64;
        else if (p == "CTRL" || p == "CONTROL")
            mask |= 4;
        else if (p == "ALT" || p == "MOD1")
            mask |= 8;
        else if (p == "SHIFT")
            mask |= 1;
        else
            return false;
    }
    const QString last = parts.last().trimmed();
    if (last.isEmpty())
        return false;
    if (modmask)
        *modmask = mask;
    if (key)
        *key = last;
    return true;
}

void Hotkey::rebind(const QString &keys) {
    const QString trimmed = keys.trimmed();
    if (trimmed == m_keys)
        return;
    if (m_bound && !m_keys.isEmpty()) {
        QProcess::execute("hyprctl", {"eval", unbindLua(m_keys)});
        m_bound = false;
    }
    ++m_generation;
    m_keys = trimmed;
    m_modmask = 0;
    m_key.clear();
    if (m_keys.isEmpty() || !parseKeys(m_keys, &m_modmask, &m_key)) {
        setState(State::Waiting);
        return;
    }
    if (!qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE").isEmpty()
        && !QStandardPaths::findExecutable("hyprctl").isEmpty()) {
        bind();
    }
}

void Hotkey::start() {
    if (qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE").isEmpty()
        || QStandardPaths::findExecutable("hyprctl").isEmpty()) {
        setState(State::NoHyprland);
        return;
    }
    listen();
    if (!m_keys.isEmpty() && !m_key.isEmpty())
        bind();
}

void Hotkey::listen() {
    if (m_events.state() != QLocalSocket::UnconnectedState)
        return;
    const QString path = qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" + qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE")
                         + "/.socket2.sock";
    m_buffer.clear();
    m_events.connectToServer(path);
}

void Hotkey::bind() {
    if (m_keys.isEmpty() || m_key.isEmpty()) {
        m_bound = false;
        setState(State::Waiting);
        return;
    }
    // Look first: the key might be Omarchy's now, after an update.
    const quint64 gen = ++m_generation;
    auto *look = new QProcess(this);
    connect(look, &QProcess::errorOccurred, this, [this, look, gen](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart)
            return;
        look->deleteLater();
        if (gen == m_generation) {
            m_bound = false;
            setState(State::NoHyprland);
        }
    });
    connect(look, &QProcess::finished, this, [this, look, gen](int exitCode, QProcess::ExitStatus exitStatus) {
        look->deleteLater();
        if (gen != m_generation)
            return;
        if (exitStatus != QProcess::NormalExit || exitCode != 0) {
            m_bound = false;
            setState(State::NoHyprland);
            return;
        }
        const QByteArray raw = look->readAllStandardOutput();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
        if (err.error != QJsonParseError::NoError || !doc.isArray()) {
            // Never unbind/clobber an existing key when hyprctl output is unreadable.
            m_bound = false;
            setState(State::NoHyprland);
            return;
        }
        QString owner;
        if (!isFree(raw, m_modmask, m_key, m_description, &owner)) {
            m_bound = false;
            setState(State::Taken, owner);
            return;
        }
        auto *add = new QProcess(this);
        connect(add, &QProcess::errorOccurred, this, [this, add, gen](QProcess::ProcessError perr) {
            if (perr != QProcess::FailedToStart)
                return;
            add->deleteLater();
            if (gen == m_generation) {
                m_bound = false;
                setState(State::NoHyprland);
            }
        });
        connect(add, &QProcess::finished, this, [this, add, gen](int code, QProcess::ExitStatus status) {
            add->deleteLater();
            if (gen != m_generation)
                return;
            m_bound = (status == QProcess::NormalExit && code == 0);
            setState(m_bound ? State::Bound : State::NoHyprland);
        });
        add->start("hyprctl", {"eval", bindLua(m_keys, m_command, m_description, m_release)});
    });
    look->start("hyprctl", {"binds", "-j"});
}

bool Hotkey::isFree(const QByteArray &bindsJson, int modmask, const QString &key, const QString &description,
                    QString *owner) {
    // A modifier key on its own (Super_L) is taken by any binding of it,
    // whatever modifiers that binding names.
    static const QStringList modifiers{"Super_L", "Super_R", "Alt_L", "Alt_R", "Control_L", "Control_R", "Shift_L",
                                       "Shift_R", "Meta_L", "Meta_R", "Hyper_L", "Hyper_R"};
    const bool lone = modifiers.contains(key, Qt::CaseInsensitive);
    for (const QJsonValue &v : QJsonDocument::fromJson(bindsJson).array()) {
        const QJsonObject b = v.toObject();
        if ((!lone && b.value("modmask").toInt() != modmask)
            || b.value("key").toString().compare(key, Qt::CaseInsensitive) != 0
            || !b.value("submap").toString().isEmpty())
            continue;
        // Our own binding from before a restart doesn't count.
        if (b.value("description").toString() == description)
            continue;
        if (owner)
            *owner = b.value("description").toString();
        return false;
    }
    return true;
}

QString Hotkey::bindLua(const QString &keys, const QString &command, const QString &description, bool release) {
    // Only our own fixed strings go in, but quote them properly anyway.
    const auto lua = [](QString s) { return '"' + s.replace('\\', "\\\\").replace('"', "\\\"") + '"'; };
    return QStringLiteral("hl.unbind(%1); hl.bind(%1, hl.dsp.exec_cmd(%2), { description = %3%4 })")
        .arg(lua(keys), lua(command), lua(description), release ? QStringLiteral(", release = true") : QString());
}

QString Hotkey::unbindLua(const QString &keys) {
    QString k = keys;
    return QStringLiteral("hl.unbind(\"%1\")").arg(k.replace('"', ""));
}

void Hotkey::setState(State s, const QString &owner) {
    if (s == m_state && owner == m_takenBy)
        return;
    m_state = s;
    m_takenBy = owner;
    emit stateChanged();
}
