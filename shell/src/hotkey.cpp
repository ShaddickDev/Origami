#include "hotkey.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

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

void Hotkey::start() {
    if (qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE").isEmpty()
        || QStandardPaths::findExecutable("hyprctl").isEmpty()) {
        setState(State::NoHyprland);
        return;
    }
    listen();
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
    // Look first: the key might be Omarchy's now, after an update.
    auto *look = new QProcess(this);
    connect(look, &QProcess::finished, this, [this, look] {
        look->deleteLater();
        QString owner;
        if (!isFree(look->readAllStandardOutput(), m_modmask, m_key, m_description, &owner)) {
            m_bound = false;
            setState(State::Taken, owner);
            return;
        }
        auto *add = new QProcess(this);
        connect(add, &QProcess::finished, this, [this, add](int code) {
            add->deleteLater();
            m_bound = code == 0;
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
