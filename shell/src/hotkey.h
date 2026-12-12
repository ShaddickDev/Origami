#pragma once

#include <QLocalSocket>
#include <QObject>
#include <QTimer>

// A Hyprland key that runs a command, added while this program runs and
// gone when it stops: nothing is written to any config file, so there's
// nothing to clean up. Hyprland drops such keys when its config reloads
// (Omarchy does that on every theme change), so it binds again then. It
// never takes a key Omarchy or the user already uses.
class Hotkey : public QObject {
    Q_OBJECT

public:
    enum class State { Waiting, Bound, Taken, NoHyprland };

    // keys as Hyprland writes them ("SUPER + PERIOD"), modmask and key as
    // `hyprctl binds` reports them (64, "PERIOD").
    // release: runs when the key is let go, for a modifier tapped on its own
    // ("SUPER + Super_L"); Hyprland skips it when another key was pressed
    // during the hold, so Super + anything else still works.
    Hotkey(const QString &keys, int modmask, const QString &key, const QString &command, const QString &description,
           bool release = false, QObject *parent = nullptr);
    ~Hotkey() override;
    void start();
    // Move the runtime binding to new keys (empty unbinds it).
    void rebind(const QString &keys);
    static bool parseKeys(const QString &keys, int *modmask, QString *key);
    State state() const { return m_state; }
    // Who has the key, when it's taken.
    QString takenBy() const { return m_takenBy; }

    // Whether `hyprctl binds -j` shows the key free (or bound by us), and if
    // not, whose it is.
    static bool isFree(const QByteArray &bindsJson, int modmask, const QString &key, const QString &description,
                       QString *owner = nullptr);
    // The Lua that binds or unbinds it.
    static QString bindLua(const QString &keys, const QString &command, const QString &description,
                           bool release = false);
    static QString unbindLua(const QString &keys);
    // Quit Qt's event loop cleanly on SIGTERM/SIGINT so ~Hotkey() unbinds.
    static void installQuitSignals();

signals:
    void stateChanged();

private:
    void bind();
    void listen();
    void setState(State s, const QString &owner = {});

    QString m_keys, m_key, m_command, m_description, m_takenBy;
    int m_modmask;
    bool m_release = false;
    State m_state = State::Waiting;
    bool m_bound = false;
    quint64 m_generation = 0;
    QLocalSocket m_events;
    QByteArray m_buffer;
    QTimer m_retry;
};
