#pragma once

#include <QDBusServiceWatcher>
#include <QList>
#include <QObject>
#include <QRect>
#include <QStringList>

// What origamid knows about the desktop, and the actions it offers. The
// app never talks to a compositor itself: this goes through origamid's
// D-Bus service (docs/dbus.md). Tests and screenshots use a stand-in.
class OrigamiClient : public QObject {
    Q_OBJECT

public:
    struct Monitor {
        QString name;
        QRect geometry;
        bool focused = false;
        QString workspace;
    };
    struct Workspace {
        QString id, name, monitor;
        int windows = 0;
        bool active = false, focused = false, special = false;
    };
    struct Window {
        QString id, title, appId, workspace, monitor;
        QRect geometry;
        bool focused = false, floating = false;
    };
    struct State {
        QString compositor;
        QList<Monitor> monitors;
        QList<Workspace> workspaces;
        QList<Window> windows;
    };
    enum class Status { Connecting, Ready, Missing };

    explicit OrigamiClient(QObject *parent = nullptr) : QObject(parent) {}

    // origamid's State() JSON.
    static State parse(const QByteArray &json, bool *ok = nullptr);

    const State &state() const { return m_state; }
    Status status() const { return m_status; }
    QString problem() const { return m_problem; }

    virtual void focusWindow(const QString &id) = 0;
    virtual void focusWorkspace(const QString &id) = 0;
    virtual void moveWindow(const QString &window, const QString &workspace) = 0;
    // Starts origamid when it isn't running; false when it can't be found.
    virtual bool start() { return false; }

signals:
    void stateChanged();
    void statusChanged();

protected:
    void setState(const State &state);
    void setStatus(Status status, const QString &problem = {});

    State m_state;
    Status m_status = Status::Connecting;
    QString m_problem;
};

// The real one, on the session bus.
class DBusOrigamiClient : public OrigamiClient {
    Q_OBJECT

public:
    explicit DBusOrigamiClient(QObject *parent = nullptr);
    void focusWindow(const QString &id) override;
    void focusWorkspace(const QString &id) override;
    void moveWindow(const QString &window, const QString &workspace) override;
    bool start() override;

private slots:
    void onChanged(const QStringList &topics);

private:
    void refresh();
    void call(const QString &method, const QVariantList &args);

    QDBusServiceWatcher m_watcher;
};

// Made-up monitors and windows: for screenshots and tests, never anyone's own.
class DemoOrigamiClient : public OrigamiClient {
    Q_OBJECT

public:
    explicit DemoOrigamiClient(QObject *parent = nullptr);
    void focusWindow(const QString &id) override;
    void focusWorkspace(const QString &id) override;
    void moveWindow(const QString &window, const QString &workspace) override;
    QStringList calls;
};
