#include "origamiclient.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QImage>
#include <QPainter>
#include <QLinearGradient>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

static const QString kService = QStringLiteral("io.github.shaddickdev.Origami");
static const QString kPath = QStringLiteral("/io/github/shaddickdev/Origami");
static const QString kInterface = QStringLiteral("io.github.shaddickdev.Origami.Compositor1");
static const QString kDesktop = QStringLiteral("io.github.shaddickdev.Origami.Desktop1");
static const QString kModules = QStringLiteral("io.github.shaddickdev.Origami.Modules1");
static const QString kShells = QStringLiteral("io.github.shaddickdev.Origami.Shells1");
static const QString kWallpapers = QStringLiteral("io.github.shaddickdev.Origami.Wallpapers1");
static const QString kColors = QStringLiteral("io.github.shaddickdev.Origami.Colors1");
static const QString kLiquid = QStringLiteral("io.github.shaddickdev.Origami.Liquid1");
static const QString kApps = QStringLiteral("io.github.shaddickdev.Origami.Apps1");
#ifdef ORIGAMI_DEV_BUILD
static const QString kAi = QStringLiteral("io.github.shaddickdev.Origami.Ai1");
#endif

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

OrigamiClient::WallpaperPage OrigamiClient::parseWallpaperPage(const QByteArray &json, bool *ok) {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (ok)
        *ok = err.error == QJsonParseError::NoError && doc.isObject();
    const QJsonObject o = doc.object();
    WallpaperPage page;
    page.page = o.value("page").toInt(1);
    page.lastPage = o.value("last_page").toInt(1);
    page.total = o.value("total").toInteger();
    page.seed = o.value("seed").toString();
    for (const QJsonValue &v : o.value("wallpapers").toArray()) {
        const QJsonObject w = v.toObject();
        Wallpaper p;
        p.id = w.value("id").toString();
        p.page = w.value("page").toString();
        p.thumb = w.value("thumb").toString();
        p.saved = w.value("saved").toString();
        p.width = w.value("width").toInt();
        p.height = w.value("height").toInt();
        for (const QJsonValue &c : w.value("colors").toArray())
            p.colors << c.toString();
        if (!p.id.isEmpty())
            page.wallpapers << p;
    }
    return page;
}

QList<OrigamiClient::SavedWallpaper> OrigamiClient::parseSavedWallpapers(const QByteArray &json) {
    QList<SavedWallpaper> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).array()) {
        const QJsonObject o = v.toObject();
        SavedWallpaper s{o.value("id").toString(), o.value("file").toString(), o.value("page").toString(),
                         o.value("current").toBool(), o.value("thumb").toString()};
        if (!s.id.isEmpty())
            out << s;
    }
    return out;
}

QList<OrigamiClient::WallhavenCollection> OrigamiClient::parseCollections(const QByteArray &json) {
    QList<WallhavenCollection> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).array()) {
        const QJsonObject o = v.toObject();
        out << WallhavenCollection{o.value("id").toInteger(), o.value("label").toString(), o.value("count").toInteger()};
    }
    return out;
}

void OrigamiClient::setColorsState(const QString &mode, bool matugen, const QMap<QString, QString> &palette) {
    m_colorsMode = mode;
    m_matugen = matugen;
    m_colorsPalette = palette;
    emit colorsChanged();
}

void OrigamiClient::setColorsBusy(bool busy) {
    m_colorsBusy = busy;
    emit colorsChanged();
}

void OrigamiClient::setSavedWallpapers(const QList<SavedWallpaper> &saved) {
    m_saved = saved;
    emit savedWallpapersChanged();
}

void OrigamiClient::setCollections(const QList<WallhavenCollection> &c) {
    m_collections = c;
    emit collectionsChanged();
}

void OrigamiClient::setWallhavenAccountState(const QString &user, bool key) {
    m_wallhavenUser = user;
    m_wallhavenKey = key;
    emit wallhavenAccountChanged();
}

void OrigamiClient::setSettingWallpaper(const QString &id) {
    m_settingWallpaper = id;
    emit savedWallpapersChanged();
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
    bus.connect(kService, kPath, kWallpapers, "Done", this, SLOT(onWallpapersDone(uint, bool, QString, QString)));
    bus.connect(kService, kPath, kColors, "ColorsChanged", this, SLOT(onColorsChanged(bool, QString)));
    bus.connect(kService, kPath, kLiquid, "LiquidChanged", this, SLOT(onLiquidChanged(bool, QString)));
    bus.connect(kService, kPath, kApps, "AppsRemoved", this, SLOT(onAppsRemoved(bool, QString, QString)));
#ifdef ORIGAMI_DEV_BUILD
    bus.connect(kService, kPath, kAi, "PromptProgress", this, SLOT(onAiPromptProgress(QString, QString)));
    bus.connect(kService, kPath, kAi, "PromptFinished", this, SLOT(onAiPromptFinished(QString, bool, QString)));
    bus.connect(kService, kPath, kAi, "GithubAuthCode", this, SLOT(onGithubAuthCode(QString, QString)));
    bus.connect(kService, kPath, kAi, "GithubAuthFinished", this, SLOT(onGithubAuthFinished(bool, QString, QString)));
    bus.connect(kService, kPath, kAi, "GithubPushProgress", this, SLOT(onGithubPushProgress(QString)));
    bus.connect(kService, kPath, kAi, "GithubPushFinished", this, SLOT(onGithubPushFinished(bool, QString, QString, QString)));
#endif
    bus.connect(kService, kPath, kModules, "ModulesChanged", this, SLOT(refreshModulesSlot()));
    connect(&m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &owner) {
                if (owner.isEmpty()) {
                    m_applying.clear();
                    m_busyModule.clear();
                    m_busyShell.clear();
                    m_colorsBusy = false;
                    m_settingWallpaper.clear();
                    m_makingTheme = false;
                    m_syncInFlight = false;
                    m_syncPending = false;
                    setStatus(Status::Missing, tr("origamid stopped."));
                    emit modulesChanged();
                    emit themesChanged();
                    emit colorsChanged();
                } else {
                    connected();
                }
            });
    if (bus.interface()->isServiceRegistered(kService))
        connected();
    else
        refresh(); // Calling State activates the installed D-Bus service.
}

void DBusOrigamiClient::refresh() {
    const quint64 gen = ++m_stateGen;
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kInterface, "State");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 3000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, gen](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (gen < m_stateGen)
            return; // Drop stale reply overtaken by a newer State() call.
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
    refreshSavedWallpapers();
    refreshWallhavenAccount();
    refreshColors();
    refreshLiquid();
    refreshLogin();
    refreshShortcuts();
    refreshSources();
    refreshWallpaperEngineStatus();
    refreshMatugenRemovable();
#ifdef ORIGAMI_DEV_BUILD
    refreshAiModels();
#endif
    {
        QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "HasPexelsKey");
        auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
        connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
            w->deleteLater();
            QDBusPendingReply<bool> reply = *w;
            if (!reply.isError())
                setHasPexelsKey(reply.value());
        });
    }
    {
        QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kModules, "OmagamiPending");
        auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
        connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
            w->deleteLater();
            QDBusPendingReply<bool> reply = *w;
            if (!reply.isError())
                setOmagamiPending(reply.value());
        });
    }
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
    // Listing checks installed packages: give it a moment.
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

void DBusOrigamiClient::migrateOmagami() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kModules, "MigrateOmagami");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 60000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QStringList> reply = *w;
        if (reply.isError()) {
            emit omagamiMigrated(false, {}, reply.error().message());
            return;
        }
        setOmagamiPending(false);
        emit omagamiMigrated(true, reply.value(), {});
        refreshModules();
    });
}

void DBusOrigamiClient::refreshLiquid() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kLiquid, "Status");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError())
            return;
        const QJsonObject o = QJsonDocument::fromJson(reply.value().toUtf8()).object();
        LiquidStatus s;
        s.state = o.value("state").toString();
        s.builtFor = o.value("built_for").toString();
        s.running = o.value("running").toString();
        s.installed = o.value("installed").toString();
        s.canRebuild = o.value("can_rebuild").toBool();
        s.rebuilding = o.value("rebuilding").toBool();
        for (const QJsonValue &m : o.value("missing").toArray())
            s.missing << m.toString();
        setLiquid(s);
    });
}

void DBusOrigamiClient::rebuildLiquid() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kLiquid, "Rebuild");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            emit liquidRebuilt(false, w->error().message());
        refreshLiquid();
    });
}

void DBusOrigamiClient::onLiquidChanged(bool ok, const QString &error) {
    emit liquidRebuilt(ok, error);
    refreshLiquid();
}

void DBusOrigamiClient::refreshColors() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kColors, "Status");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError())
            return;
        const QJsonObject o = QJsonDocument::fromJson(reply.value().toUtf8()).object();
        QMap<QString, QString> palette;
        const QJsonObject p = o.value("palette").toObject();
        for (auto it = p.begin(); it != p.end(); ++it)
            palette.insert(it.key(), it.value().toString());
        setColorsState(o.value("mode").toString("off"), o.value("matugen").toBool(), palette);
    });
}

void DBusOrigamiClient::setColorsMode(const QString &mode, const QStringList &got) {
    if (colorsBusy())
        return;
    setColorsBusy(true);
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kColors, "SetMode");
    msg.setArguments({mode, got});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            onColorsChanged(false, w->error().message());
    });
}

void DBusOrigamiClient::colorsLeftovers(std::function<void(QStringList)> done) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kColors, "Leftovers");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 15000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [done](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QStringList> reply = *w;
        done(reply.isError() ? QStringList() : reply.value());
    });
}

void DBusOrigamiClient::onColorsChanged(bool ok, const QString &error) {
    // The watcher's changes come with nothing busy; a mode change ends one.
    const bool mine = colorsBusy();
    setColorsBusy(false);
    if (mine)
        emit colorsDone(ok, error);
    refreshColors();
}

void DBusOrigamiClient::wallpaperCall(const QString &method, const QVariantList &args, const QString &kind) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, method);
    msg.setArguments(args);
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, kind](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<uint> reply = *w;
        if (reply.isError()) {
            const QString err = reply.error().message();
            if (kind == "save") {
                setSettingWallpaper({});
                emit wallpaperProblem(err);
                return;
            }
            if (kind.startsWith("set:")) {
                setSettingWallpaper({});
                emit wallpaperSet(kind.mid(4), false, err);
                return;
            }
            if (kind == "theme") {
                m_makingTheme = false;
                emit themeMade({}, false, err);
                emit savedWallpapersChanged();
                return;
            }
            if (kind.startsWith("moving:") || kind.startsWith("moving-more:")) {
                emit movingProblem(kind.section(':', 1), err);
                return;
            }
            if (kind.startsWith("catalog")) {
                emit catalogProblem(err);
                return;
            }
            if (kind.startsWith("install:") || kind.startsWith("remove:")) {
                emit catalogThemeDone(kind.section(':', 1), kind.startsWith("install:"), false, err);
                return;
            }
            emit wallpaperProblem(err);
            return;
        }
        // Only the newest search counts: an older one answering late is dropped.
        if (kind == "page" || kind == "more")
            for (auto it = m_wallpaperTokens.begin(); it != m_wallpaperTokens.end();)
                it = (it.value() == "page" || it.value() == "more") ? m_wallpaperTokens.erase(it) : std::next(it);
        if (kind.startsWith("catalog"))
            for (auto it = m_wallpaperTokens.begin(); it != m_wallpaperTokens.end();)
                it = it.value().startsWith("catalog") ? m_wallpaperTokens.erase(it) : std::next(it);
        if (kind.startsWith("moving:") || kind.startsWith("moving-more:")) {
            const QString provider = kind.section(':', 1);
            for (auto it = m_wallpaperTokens.begin(); it != m_wallpaperTokens.end();)
                it = ((it.value() == "moving:" + provider) || (it.value() == "moving-more:" + provider))
                         ? m_wallpaperTokens.erase(it)
                         : std::next(it);
        }
        m_wallpaperTokens.insert(reply.value(), kind);
        if (m_early.contains(reply.value())) {
            const Early e = m_early.take(reply.value());
            onWallpapersDone(reply.value(), e.ok, e.error, e.json);
        }
    });
}

void DBusOrigamiClient::searchWallpapers(const QString &query, const QString &sort, int page, const QString &seed) {
    wallpaperCall("Search", {query, sort, uint(qMax(1, page)), seed}, page > 1 ? "more" : "page");
}

void DBusOrigamiClient::openCollection(qint64 id, int page) {
    wallpaperCall("Collection", {quint64(id), uint(qMax(1, page))}, page > 1 ? "more" : "page");
}

void DBusOrigamiClient::searchCatalog(const QString &query, const QString &hue, int page, bool refresh) {
    wallpaperCall("ThemeCatalog", {query, hue, uint(qMax(1, page)), refresh}, page > 1 ? "catalog-more" : "catalog");
}

void DBusOrigamiClient::searchPalettes(const QString &source, const QString &query, const QString &hue, int page) {
    wallpaperCall("PaletteCatalog", {source, query, hue, uint(qMax(1, page))}, page > 1 ? "catalog-more" : "catalog");
}

void DBusOrigamiClient::installCatalogTheme(const QString &slug, bool accepted) {
    wallpaperCall("InstallTheme", {slug, accepted}, "install:" + slug);
}

void DBusOrigamiClient::removeCatalogTheme(const QString &slug) {
    wallpaperCall("RemoveTheme", {slug}, "remove:" + slug);
}

void DBusOrigamiClient::makeTheme(const QString &source, bool putOn) {
    if (m_makingTheme)
        return;
    m_makingTheme = true;
    emit savedWallpapersChanged();
    wallpaperCall("MakeTheme", {source, putOn}, "theme");
}

void DBusOrigamiClient::refreshCollections() { wallpaperCall("Collections", {}, "collections"); }

void DBusOrigamiClient::saveWallpaper(const QString &id) {
    if (!settingWallpaper().isEmpty())
        return;
    setSettingWallpaper(id);
    wallpaperCall("Save", {id}, "save");
}

void DBusOrigamiClient::setWallpaper(const QString &id) {
    if (!settingWallpaper().isEmpty())
        return;
    setSettingWallpaper(id);
    wallpaperCall("Set", {id}, "set:" + id);
}

// One call to Desktop1, its answer (or error) handed to `done`.
static void askDesktop(QObject *owner, const QString &method, const QVariantList &args, int timeout,
                       std::function<void(const QDBusMessage &reply, const QString &error)> done) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kDesktop, method);
    msg.setArguments(args);
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, timeout), owner);
    QObject::connect(watch, &QDBusPendingCallWatcher::finished, owner, [done](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        done(w->reply(), w->isError() ? w->error().message() : QString());
    });
}

void DBusOrigamiClient::refreshChoice(const QString &kind) {
    askDesktop(this, "Choice", {kind}, 10000, [this, kind](const QDBusMessage &reply, const QString &error) {
        if (!error.isEmpty() || reply.arguments().isEmpty())
            return;
        const QJsonObject o = QJsonDocument::fromJson(reply.arguments().first().toString().toUtf8()).object();
        Choice c;
        for (const QJsonValue &v : o["options"].toArray())
            c.options << v.toString();
        c.current = o["current"].toString();
        emit choiceFound(kind, c);
    });
}

void DBusOrigamiClient::setChoice(const QString &kind, const QString &name) {
    askDesktop(this, "SetChoice", {kind, name}, 60000, [this, kind](const QDBusMessage &, const QString &error) {
        emit choiceDone(kind, error.isEmpty(), error);
        refreshChoice(kind);
    });
}

void DBusOrigamiClient::refreshLogin() {
    askDesktop(this, "LoginStatus", {}, 5000, [this](const QDBusMessage &reply, const QString &error) {
        if (!error.isEmpty() || reply.arguments().isEmpty())
            return;
        const QJsonObject o = QJsonDocument::fromJson(reply.arguments().first().toString().toUtf8()).object();
        LoginStatus l;
        l.offered = o["offered"].toBool();
        l.active = o["active"].toBool();
        l.encrypted = o["encrypted"].toBool();
        l.whyNot = o["why_not"].toString();
        setLoginStatus(l);
    });
}

void DBusOrigamiClient::setLogin(bool on) {
    // The admin dialog can stay open a while.
    askDesktop(this, "SetLogin", {on}, 300000, [this, on](const QDBusMessage &, const QString &error) {
        emit loginDone(on, error.isEmpty(), error);
        refreshLogin();
    });
}

void DBusOrigamiClient::refreshProfiles() {
    askDesktop(this, "Profiles", {}, 5000, [this](const QDBusMessage &reply, const QString &error) {
        if (error.isEmpty() && !reply.arguments().isEmpty())
            setProfiles(reply.arguments().first().toStringList());
    });
}

void DBusOrigamiClient::saveProfile(const QString &name) {
    askDesktop(this, "SaveProfile", {name}, 20000, [this, name](const QDBusMessage &, const QString &error) {
        emit profileDone("save", name, error.isEmpty(), error);
        refreshProfiles();
    });
}

void DBusOrigamiClient::loadProfile(const QString &name) {
    askDesktop(this, "LoadProfile", {name}, 120000, [this, name](const QDBusMessage &, const QString &error) {
        emit profileDone("load", name, error.isEmpty(), error);
        refreshModules();
        refreshThemes();
    });
}

void DBusOrigamiClient::forgetProfile(const QString &name) {
    askDesktop(this, "ForgetProfile", {name}, 5000, [this, name](const QDBusMessage &, const QString &error) {
        emit profileDone("forget", name, error.isEmpty(), error);
        refreshProfiles();
    });
}

static QList<OrigamiClient::ShortcutEntry> parseShortcuts(const QByteArray &json) {
    QList<OrigamiClient::ShortcutEntry> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).array()) {
        const QJsonObject o = v.toObject();
        OrigamiClient::ShortcutEntry e;
        e.id = o["id"].toString();
        e.original = o["original"].toString();
        e.keys = o["keys"].toString();
        e.defaultKeys = o["default_keys"].toString();
        e.description = o["description"].toString();
        e.group = o["group"].toString();
        e.owner = o["owner"].toString();
        e.source = o["source"].toString();
        e.special = o["special"].toString();
        for (const QJsonValue &d : o["descriptions"].toArray())
            e.descriptions << d.toString();
        e.mouse = o["mouse"].toBool();
        e.shared = o["shared"].toBool();
        e.modified = o["modified"].toBool();
        if (!e.id.isEmpty())
            out << e;
    }
    return out;
}

void DBusOrigamiClient::refreshShortcuts() {
    askDesktop(this, "Shortcuts", {}, 5000, [this](const QDBusMessage &reply, const QString &error) {
        if (error.isEmpty() && !reply.arguments().isEmpty())
            setShortcuts(parseShortcuts(reply.arguments().first().toString().toUtf8()));
    });
}

void DBusOrigamiClient::applyShortcuts(const QMap<QString, QString> &changes) {
    QJsonObject obj;
    for (auto it = changes.cbegin(); it != changes.cend(); ++it)
        obj.insert(it.key(), it.value());
    const QString payload = QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    askDesktop(this, "ApplyShortcuts", {payload}, 15000, [this](const QDBusMessage &, const QString &error) {
        emit shortcutsDone(error.isEmpty(), error);
        refreshShortcuts();
        refreshModules();
    });
}

void DBusOrigamiClient::resetShortcuts() {
    askDesktop(this, "ResetShortcuts", {}, 15000, [this](const QDBusMessage &, const QString &error) {
        emit shortcutsDone(error.isEmpty(), error);
        refreshShortcuts();
    });
}

void DBusOrigamiClient::setShortcutCapture(bool on) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kDesktop, "CaptureShortcuts");
    msg.setArguments({on});
    QDBusConnection::sessionBus().asyncCall(msg, 3000);
}

void DBusOrigamiClient::searchMoving(const QString &provider, const QString &query, int page) {
    wallpaperCall("MovingSearch", {provider, query, uint(qMax(1, page))},
                  (page > 1 ? "moving-more:" : "moving:") + provider);
}

void DBusOrigamiClient::setMoving(const QString &provider, const QString &id) {
    if (!settingWallpaper().isEmpty())
        return;
    setSettingWallpaper(provider + "-" + id);
    wallpaperCall("MovingSet", {provider, id}, "set:" + provider + "-" + id);
}

void DBusOrigamiClient::setPexelsKey(const QString &key) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "SetPexelsKey");
    msg.setArguments({key});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, key](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            emit movingProblem(QString(), w->error().message());
        else
            setHasPexelsKey(!key.trimmed().isEmpty());
    });
}

void DBusOrigamiClient::useSavedWallpaper(const QString &file) {
    if (!settingWallpaper().isEmpty())
        return;
    const QString id = QFileInfo(file).completeBaseName().section('-', 1);
    setSettingWallpaper(id);
    wallpaperCall("UseSaved", {file}, "set:" + id);
}

void DBusOrigamiClient::forgetWallpaper(const QString &id) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "Forget");
    msg.setArguments({id});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            emit wallpaperProblem(w->error().message());
        refreshSavedWallpapers();
    });
}

void DBusOrigamiClient::refreshSavedWallpapers() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "Saved");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (!reply.isError())
            setSavedWallpapers(parseSavedWallpapers(reply.value().toUtf8()));
    });
}

void DBusOrigamiClient::refreshWallhavenAccount() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "Account");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError())
            return;
        const QJsonObject o = QJsonDocument::fromJson(reply.value().toUtf8()).object();
        setWallhavenAccountState(o.value("username").toString(), o.value("key").toBool());
        if (wallhavenKey())
            refreshCollections();
    });
}

void DBusOrigamiClient::setWallhavenAccount(const QString &username, const QString &key) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "SetAccount");
    msg.setArguments({username, key});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            emit wallpaperProblem(w->error().message());
        else
            setCollections({});
        refreshWallhavenAccount();
    });
}

void DBusOrigamiClient::onWallpapersDone(uint token, bool ok, const QString &error, const QString &json) {
    if (!m_wallpaperTokens.contains(token)) {
        // Its reply may still be on the way; keep a few.
        if (m_early.size() > 16)
            m_early.erase(m_early.begin());
        m_early.insert(token, {ok, error, json});
        return;
    }
    const QString kind = m_wallpaperTokens.take(token);
    if (kind == "save") {
        setSettingWallpaper({});
        if (ok) {
            refreshSavedWallpapers();
            emit wallpaperSaved();
        } else emit wallpaperProblem(error);
        return;
    }
    if (kind == "custom-theme") {
        const QJsonArray arr = ok ? QJsonDocument::fromJson("[" + json.toUtf8() + "]").array() : QJsonArray();
        const QString id = arr.isEmpty() ? QString() : arr.at(0).toString();
        emit customThemeSaved(id, ok, error);
        refreshThemes();
        refreshMatugenRemovable();
        return;
    }
    if (kind == "theme-from-files") {
        m_makingTheme = false;
        const QJsonArray arr = ok ? QJsonDocument::fromJson("[" + json.toUtf8() + "]").array() : QJsonArray();
        const QString id = arr.isEmpty() ? QString() : arr.at(0).toString();
        emit themeMade(id, ok, error);
        refreshThemes();
        refreshColors();
        refreshMatugenRemovable();
        return;
    }
    if (kind == "fork-theme") {
        const QJsonArray arr = ok ? QJsonDocument::fromJson("[" + json.toUtf8() + "]").array() : QJsonArray();
        const QString id = arr.isEmpty() ? QString() : arr.at(0).toString();
        emit themeForked(id, ok, error);
        refreshThemes();
        return;
    }
    if (kind == "extract-palette") {
        QMap<QString, QString> colors;
        if (ok) {
            const QJsonObject obj = QJsonDocument::fromJson(json.toUtf8()).object();
            for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
                colors.insert(it.key(), it.value().toString());
        }
        emit paletteExtracted(colors, ok, error);
        return;
    }
    if (kind == "test-source") {
        SourceHealth h;
        if (ok) {
            const QJsonObject o = QJsonDocument::fromJson(json.toUtf8()).object();
            h.id = o["id"].toString();
            h.ok = o["ok"].toBool();
            h.state = o["state"].toString();
            h.message = o["message"].toString();
            h.latencyMs = o["latency_ms"].toVariant().toLongLong();
        } else {
            h.ok = false;
            h.state = QStringLiteral("error");
            h.message = error;
        }
        emit sourceTested(h);
        return;
    }
    if (kind == "discover" || kind == "discover-more") {
        if (!ok) {
            emit discoverProblem(error);
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(json.toUtf8()).object();
        DiscoverPage p;
        p.page = o["page"].toInt(1);
        p.lastPage = o["last_page"].toInt(1);
        p.hasMore = o["has_more"].toBool();
        p.seed = o["seed"].toString();
        for (const QJsonValue &w : o["warnings"].toArray())
            p.warnings.append(w.toString());
        for (const QJsonValue &v : o["items"].toArray()) {
            const QJsonObject it = v.toObject();
            DiscoverItem d;
            d.source = it["source"].toString();
            d.sourceName = it["source_name"].toString();
            d.id = it["id"].toString();
            d.media = it["media"].toString();
            d.title = it["title"].toString();
            d.page = it["page"].toString();
            d.downloadUrl = it["download_url"].toString();
            d.thumb = it["thumb"].toString();
            d.saved = it["saved"].toString();
            d.width = it["width"].toInt();
            d.height = it["height"].toInt();
            d.size = it["size"].toVariant().toLongLong();
            for (const QJsonValue &c : it["colors"].toArray())
                d.colors.append(c.toString());
            p.items.append(d);
        }
        emit discoverFound(p, kind == "discover-more");
        return;
    }
    if (kind.startsWith("moving:") || kind.startsWith("moving-more:")) {
        const QString provider = kind.section(':', 1);
        if (!ok) {
            emit movingProblem(provider, error);
            return;
        }
        QList<MovingClip> clips;
        for (const QJsonValue &v : QJsonDocument::fromJson(json.toUtf8()).array()) {
            const QJsonObject o = v.toObject();
            clips.append({o["provider"].toString(), o["id"].toString(), o["title"].toString(), o["page"].toString(),
                          o["thumb"].toString(), o["saved"].toString()});
        }
        emit movingFound(provider, clips, kind.startsWith("moving-more:"));
        return;
    }
    if (kind == "catalog" || kind == "catalog-more") {
        if (ok)
            emit catalogFound(parseCatalogPage(json.toUtf8()), kind == "catalog-more");
        else
            emit catalogProblem(error);
        return;
    }
    if (kind.startsWith("install:") || kind.startsWith("remove:")) {
        emit catalogThemeDone(kind.section(':', 1), kind.startsWith("install:"), ok, error);
        refreshThemes();
        return;
    }
    if (kind == "theme") {
        m_makingTheme = false;
        const QJsonArray arr = ok ? QJsonDocument::fromJson("[" + json.toUtf8() + "]").array() : QJsonArray();
        const QString id = arr.isEmpty() ? QString() : arr.at(0).toString();
        emit themeMade(id, ok, error);
        emit savedWallpapersChanged();
        refreshThemes();
        refreshSavedWallpapers();
        return;
    }
    if (kind.startsWith("set:")) {
        const QString id = kind.mid(4);
        setSettingWallpaper({});
        emit wallpaperSet(id, ok, error);
        refreshSavedWallpapers();
        return;
    }
    if (!ok) {
        emit wallpaperProblem(error);
        return;
    }
    if (kind == "collections")
        setCollections(parseCollections(json.toUtf8()));
    else
        emit wallpapersFound(parseWallpaperPage(json.toUtf8()), kind == "more");
}

QStringList OrigamiClient::packageManagerArgs(const QStringList &packages, bool install,
                                              const QString &osRelease,
                                              const QStringList &availableTools) {
    if (packages.isEmpty())
        return {};
    // Only package names reach the package manager, each its own argument after "--".
    static const QRegularExpression name(QStringLiteral("^[A-Za-z0-9@._+][A-Za-z0-9@._+-]*$"));
    for (const QString &p : packages)
        if (!name.match(p).hasMatch())
            return {};

    auto hasTool = [&](const QString &tool) {
        if (!availableTools.isEmpty())
            return availableTools.contains(tool);
        return !QStandardPaths::findExecutable(tool).isEmpty();
    };

    QString osText = osRelease;
    if (osText.isEmpty()) {
        QFile f(QStringLiteral("/etc/os-release"));
        if (f.open(QIODevice::ReadOnly))
            osText = QString::fromUtf8(f.readAll());
    }

    auto unquote = [](QString s) {
        s = s.trimmed();
        if (s.size() >= 2 && ((s.startsWith('"') && s.endsWith('"')) || (s.startsWith('\'') && s.endsWith('\''))))
            return s.mid(1, s.size() - 2);
        return s;
    };

    QString id;
    QString idLike;
    for (const QString &raw : osText.split('\n')) {
        const QString line = raw.trimmed();
        if (line.startsWith(QStringLiteral("ID=")))
            id = unquote(line.mid(3)).toLower();
        else if (line.startsWith(QStringLiteral("ID_LIKE=")))
            idLike = unquote(line.mid(8)).toLower();
    }

    QStringList tokens;
    if (!id.isEmpty())
        tokens << id;
    tokens << idLike.split(' ', Qt::SkipEmptyParts);

    QString pm;
    for (const QString &tok : tokens) {
        if (tok == QStringLiteral("nixos"))
            return {};
        if (tok == QStringLiteral("omarchy") || tok == QStringLiteral("arch") || tok == QStringLiteral("archlinux") ||
            tok == QStringLiteral("cachyos") || tok == QStringLiteral("endeavouros") ||
            tok == QStringLiteral("manjaro") || tok == QStringLiteral("garuda") || tok == QStringLiteral("artix") ||
            tok == QStringLiteral("steamos")) {
            if (hasTool(QStringLiteral("pacman")))
                pm = QStringLiteral("pacman");
            break;
        }
        if (tok == QStringLiteral("fedora") || tok == QStringLiteral("nobara") || tok == QStringLiteral("ultramarine") ||
            tok == QStringLiteral("rhel") || tok == QStringLiteral("centos") || tok == QStringLiteral("rocky") ||
            tok == QStringLiteral("almalinux")) {
            if (hasTool(QStringLiteral("dnf")))
                pm = QStringLiteral("dnf");
            else if (hasTool(QStringLiteral("dnf5")))
                pm = QStringLiteral("dnf5");
            break;
        }
        if (tok == QStringLiteral("debian") || tok == QStringLiteral("ubuntu") || tok == QStringLiteral("pop") ||
            tok == QStringLiteral("linuxmint") || tok == QStringLiteral("elementary") ||
            tok == QStringLiteral("zorin") || tok == QStringLiteral("kali") || tok == QStringLiteral("raspbian")) {
            if (hasTool(QStringLiteral("apt-get")))
                pm = QStringLiteral("apt-get");
            break;
        }
        if (tok == QStringLiteral("opensuse") || tok == QStringLiteral("opensuse-tumbleweed") ||
            tok == QStringLiteral("opensuse-leap") || tok == QStringLiteral("suse") || tok == QStringLiteral("sles")) {
            if (hasTool(QStringLiteral("zypper")))
                pm = QStringLiteral("zypper");
            break;
        }
    }

    if (pm.isEmpty()) {
        for (const QString &candidate :
             {QStringLiteral("pacman"), QStringLiteral("dnf"), QStringLiteral("dnf5"),
              QStringLiteral("apt-get"), QStringLiteral("zypper")}) {
            if (hasTool(candidate)) {
                pm = candidate;
                break;
            }
        }
    }

    if (pm.isEmpty())
        return {};

    QStringList args = {QStringLiteral("--"), QStringLiteral("sudo"), pm};
    if (pm == QStringLiteral("pacman")) {
        args << (install ? QStringList{QStringLiteral("-S"), QStringLiteral("--needed"), QStringLiteral("--asdeps")}
                         : QStringList{QStringLiteral("-Rns")});
    } else if (pm == QStringLiteral("dnf") || pm == QStringLiteral("dnf5")) {
        args << (install ? QStringList{QStringLiteral("install")} : QStringList{QStringLiteral("remove")});
    } else if (pm == QStringLiteral("apt-get")) {
        args << (install ? QStringList{QStringLiteral("install"), QStringLiteral("--mark-auto")}
                         : QStringList{QStringLiteral("remove")});
    } else if (pm == QStringLiteral("zypper")) {
        args << (install ? QStringList{QStringLiteral("install")} : QStringList{QStringLiteral("remove")});
    }
    args << QStringLiteral("--") << packages;
    return args;
}

void DBusOrigamiClient::changePackages(const QStringList &packages, bool install) {
    const QStringList args = packageManagerArgs(packages, install);
    if (args.isEmpty()) {
        emit packagesDone(false);
        return;
    }
    auto *p = new QProcess(this);
    connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus st) {
        p->deleteLater();
        const bool ok = st == QProcess::NormalExit && code == 0;
        refreshColors();
        refreshShells();
        emit packagesDone(ok);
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
    if (m_syncInFlight) {
        m_syncPending = true;
        return;
    }
    m_syncInFlight = true;
    m_syncPending = false;
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kModules, "Sync");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 20000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        m_syncInFlight = false;
        if (w->isError())
            setStatus(m_status, w->error().message());
        else if (!m_problem.isEmpty() && m_status == Status::Ready)
            setStatus(Status::Ready, {});
        if (m_syncPending) {
            m_syncPending = false;
            syncModules();
        }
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

static QList<OrigamiClient::Wallpaper> demoWallpapers(int page);

DemoOrigamiClient::DemoOrigamiClient(QObject *parent) : OrigamiClient(parent) {
    if (qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT")) {
        QList<SavedWallpaper> saved;
        for (const auto &wall : demoWallpapers(1))
            saved << SavedWallpaper{wall.id, wall.thumb, wall.page, saved.isEmpty(), {}};
        setSavedWallpapers(saved);
    }
    // ORIGAMI_DEMO_LIQUID picks Liquid's state, to look at each.
    setDemoLiquid(qEnvironmentVariable("ORIGAMI_DEMO_LIQUID", QStringLiteral("ready")));
    // ORIGAMI_DEMO_OMAGAMI=1 shows the card that brings an Omagami setup over.
    setOmagamiPending(qEnvironmentVariableIntValue("ORIGAMI_DEMO_OMAGAMI") == 1);
    // ORIGAMI_DEMO_LOGIN=1 shows a login screen Origami can theme; otherwise
    // the demo's drive is encrypted, as on Omarchy.
    setDemoLogin(qEnvironmentVariableIntValue("ORIGAMI_DEMO_LOGIN") == 1, qEnvironmentVariableIntValue("ORIGAMI_DEMO_LOGIN") != 1);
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
    bool loadedThemes = false;
    if (const QString path = qEnvironmentVariable("ORIGAMI_DEMO_THEMES"); !path.isEmpty()) {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            bool ok = false;
            const Themes parsed = parseThemes(f.readAll(), &ok);
            if (ok && !parsed.list.isEmpty()) {
                t = parsed;
                loadedThemes = true;
            }
        }
    }
    if (!loadedThemes) {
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
    }
    setThemes(t);
    setModules({{"origami.bar", "Origami bar", "Origami's own bar.", true, false, false},
                {"origami.spotlight", "Spotlight", "Search from a tap of Super, or Super + Period.", true, false, false},
                {"origami.frames", "Frames", "Gaps, borders and corners on your desktop.", true, false, false},
                {"origami.glass", "Glass", "Glass on your desktop.", true, false, false},
                {"origami.flyout", "Flyout picker", "Themes and wallpapers from Super + P.", true, false, false},
                {"origami.organiser", "Frame organiser", "Snap frames from Super + Ctrl + Alt + arrows.", true, false, false},
                {"origami.lock", "Lock screen style", "How Omarchy's lock screen looks.", true, false, false},
                {"origami.apps", "App colours", "GTK, Qt and Chromium-family browsers in Matugen, light, dark or custom colours.", true, false, false},
                {"origami.motion", "Moving wallpapers", "Play moving wallpapers lightly.", true, false, false},
                {"origami.shortcuts", "Shortcuts", "Remap any shortcut on your desktop.", true, false, false}});
    setShortcuts({
        {"origami:spotlight", "origami:spotlight", "SUPER + PERIOD", "SUPER + PERIOD", "Spotlight", "origami", "origami", {}, "spotlight", {"Spotlight"}, false, false, false},
        {"origami:spotlight-tap", "origami:spotlight-tap", "SUPER + Super_L", "SUPER + Super_L", "Spotlight (tap Super)", "origami", "origami", {}, "spotlight-tap", {"Spotlight (tap Super)"}, false, false, false},
        {"origami:flyout", "origami:flyout", "SUPER + P", "SUPER + P", "Flyout picker", "origami", "origami", {}, "flyout", {"Flyout picker"}, false, false, false},
        {"origami:snap", "origami:snap", "SUPER + Z", "SUPER + Z", "Snap layouts", "origami", "origami", {}, "snap", {"Snap layouts"}, false, false, false},
        {"origami:snap-left", "origami:snap-left", "SUPER + CTRL + ALT + LEFT", "SUPER + CTRL + ALT + LEFT", "Snap frame left", "origami", "origami", {}, "snap-left", {"Snap frame left"}, false, false, false},
        {"origami:snap-right", "origami:snap-right", "SUPER + CTRL + ALT + RIGHT", "SUPER + CTRL + ALT + RIGHT", "Snap frame right", "origami", "origami", {}, "snap-right", {"Snap frame right"}, false, false, false},
        {"SUPER + W", "SUPER + W", "SUPER + W", "SUPER + W", "Close window", "windows", "omarchy", "/usr/share/omarchy/default/hypr/bindings/tiling.lua", {}, {"Close window"}, false, false, false},
        {"SUPER + RETURN", "SUPER + RETURN", "SUPER + RETURN", "SUPER + RETURN", "Terminal", "apps", "omarchy", "/usr/share/omarchy/default/hypr/bindings/applications.lua", {}, {"Terminal"}, false, false, false},
        {"SUPER + SPACE", "SUPER + SPACE", "SUPER + SPACE", "SUPER + SPACE", "Launch apps", "system", "omarchy", "/usr/share/omarchy/default/hypr/bindings/utilities.lua", {}, {"Launch apps"}, false, false, false},
    });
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
    setColorsState("off", true, {});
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
    if (packages.contains("matugen")) {
        m_demoGotMatugen = install;
        setColorsState(colorsMode(), install, colorsPalette());
    }
    if (install) {
        QList<Shell> list = shells();
        for (Shell &s : list)
            for (const QString &p : packages)
                s.missing.removeAll(p);
        setShells(list);
    }
    emit packagesDone(true);
}

// Made-up pictures for the demo: soft gradients drawn once into a temp
// folder, never anything downloaded.
static QString demoPicture(const QString &id, const QColor &a, const QColor &b) {
    static QTemporaryDir dir;
    const QString path = dir.path() + "/" + id + ".png";
    if (!QFileInfo::exists(path)) {
        QImage img(320, 200, QImage::Format_RGB32);
        QPainter p(&img);
        QLinearGradient g(0, 0, 320, 200);
        g.setColorAt(0, a);
        g.setColorAt(1, b);
        p.fillRect(img.rect(), g);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 40));
        p.drawEllipse(QPointF(230, 70), 46, 46);
        p.end();
        img.save(path);
    }
    return path;
}

static QList<OrigamiClient::Wallpaper> demoWallpapers(int page) {
    static const QList<QPair<QColor, QColor>> tones = {
        {"#1e3a5f", "#e07a5f"}, {"#0b3d2e", "#9ad1aa"}, {"#3d1e6d", "#f4a6c1"}, {"#14213d", "#fca311"},
        {"#2b2d42", "#8d99ae"}, {"#264653", "#e9c46a"}, {"#3a0ca3", "#4cc9f0"}, {"#582f0e", "#ffe6a7"},
    };
    QList<OrigamiClient::Wallpaper> out;
    for (int i = 0; i < tones.size(); ++i) {
        OrigamiClient::Wallpaper w;
        w.id = QStringLiteral("demo%1%2").arg(page).arg(i);
        w.page = "https://wallhaven.cc/w/" + w.id;
        w.width = i % 3 ? 3840 : 2560;
        w.height = i % 3 ? 2160 : 1440;
        w.colors = {tones[i].first.name(), tones[i].second.name()};
        w.thumb = demoPicture(w.id, tones[i].first, tones[i].second);
        out << w;
    }
    return out;
}

void DemoOrigamiClient::searchWallpapers(const QString &query, const QString &sort, int page, const QString &) {
    calls << QStringLiteral("searchWallpapers %1 %2 %3").arg(query, sort).arg(page);
    WallpaperPage p;
    p.page = page;
    p.lastPage = 3;
    p.total = 24;
    p.wallpapers = demoWallpapers(page);
    for (Wallpaper &w : p.wallpapers)
        for (const SavedWallpaper &s : savedWallpapers())
            if (s.id == w.id)
                w.saved = s.file;
    emit wallpapersFound(p, page > 1);
}

void DemoOrigamiClient::openCollection(qint64 id, int page) {
    calls << QStringLiteral("openCollection %1 %2").arg(id).arg(page);
    WallpaperPage p;
    p.wallpapers = demoWallpapers(9).mid(0, 3);
    emit wallpapersFound(p, false);
}

void DemoOrigamiClient::refreshCollections() {
    setCollections({{7, "Calm", 3}, {8, "Night", 12}});
}

void DemoOrigamiClient::saveWallpaper(const QString &id) {
    calls << "saveWallpaper " + id;
    auto saved = savedWallpapers();
    for (const auto &wall : saved)
        if (wall.id == id) return;
    for (const auto &wall : demoWallpapers(id.mid(4, 1).toInt()))
        if (wall.id == id) saved << SavedWallpaper{id, wall.thumb, wall.page, false, {}};
    setSavedWallpapers(saved);
    emit wallpaperSaved();
}

void DemoOrigamiClient::setWallpaper(const QString &id) {
    calls << "setWallpaper " + id;
    QList<SavedWallpaper> saved = savedWallpapers();
    for (SavedWallpaper &s : saved)
        s.current = false;
    QString file;
    for (const Wallpaper &w : demoWallpapers(id.mid(4, 1).toInt()))
        if (w.id == id)
            file = w.thumb;
    bool have = false;
    for (SavedWallpaper &s : saved)
        if (s.id == id)
            have = s.current = true;
    if (!have)
        saved << SavedWallpaper{id, file, "https://wallhaven.cc/w/" + id, true, {}};
    setSavedWallpapers(saved);
    emit wallpaperSet(id, true, {});
}

void DemoOrigamiClient::useSavedWallpaper(const QString &file) {
    calls << "useSavedWallpaper " + QFileInfo(file).fileName();
    QList<SavedWallpaper> saved = savedWallpapers();
    QString id;
    for (SavedWallpaper &s : saved) {
        s.current = s.file == file;
        if (s.current)
            id = s.id;
    }
    setSavedWallpapers(saved);
    emit wallpaperSet(id, true, {});
}

void DemoOrigamiClient::forgetWallpaper(const QString &id) {
    calls << "forgetWallpaper " + id;
    QList<SavedWallpaper> saved = savedWallpapers();
    for (int i = 0; i < saved.size(); ++i)
        if (saved[i].id == id && !saved[i].current)
            saved.removeAt(i--);
    setSavedWallpapers(saved);
}

void DemoOrigamiClient::setWallhavenAccount(const QString &username, const QString &key) {
    calls << QStringLiteral("setWallhavenAccount %1 %2").arg(username, key.isEmpty() ? "-" : "key");
    setWallhavenAccountState(username, !key.isEmpty());
    if (key.isEmpty())
        setCollections({});
    else
        refreshCollections();
}

void DemoOrigamiClient::setColorsMode(const QString &mode, const QStringList &got) {
    calls << QStringLiteral("setColorsMode %1 %2").arg(mode, got.join(','));
    if (mode != "off" && !hasMatugen()) {
        emit colorsDone(false, "wallpaper colours need Matugen, which isn't installed");
        return;
    }
    QMap<QString, QString> palette;
    if (mode != "off")
        palette = {{"accent", "#ffb3ae"}, {"background", "#1a1111"}, {"foreground", "#f1dedd"},
                   {"selection", "#733330"}, {"red", "#ffb4ab"}, {"green", "#8fcf8a"},
                   {"blue", "#8ab4f0"}, {"yellow", "#e6c27a"}, {"magenta", "#d59ad8"}, {"cyan", "#7fcfd0"}};
    setColorsState(mode, hasMatugen(), palette);
    emit colorsDone(true, {});
}

void DemoOrigamiClient::colorsLeftovers(std::function<void(QStringList)> done) {
    calls << "colorsLeftovers";
    done(m_demoGotMatugen ? QStringList{"matugen"} : QStringList());
}

void DemoOrigamiClient::makeTheme(const QString &source, bool putOn) {
    calls << QStringLiteral("makeTheme %1 %2").arg(source, putOn ? "on" : "off");
    QString name = source == "downloaded" ? QStringLiteral("downloads") : source.section(':', 2).toLower();
    emit themeMade("wallhaven-" + name, true, {});
}

OrigamiClient::CatalogPage OrigamiClient::parseCatalogPage(const QByteArray &json) {
    CatalogPage out;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    out.page = o.value("page").toInt(1);
    out.lastPage = o.value("last_page").toInt(1);
    out.total = o.value("total").toInteger();
    for (const QJsonValue &v : o.value("themes").toArray()) {
        const QJsonObject t = v.toObject();
        CatalogTheme c;
        c.slug = t.value("slug").toString();
        c.id = t.value("id").toString();
        c.name = t.value("name").toString();
        c.author = t.value("author").toString();
        c.description = t.value("description").toString();
        c.repository = t.value("repository").toString();
        c.hue = t.value("hue").toString();
        c.preview = t.value("preview").toString();
        c.stars = t.value("stars").toInteger();
        c.installed = t.value("installed").toBool();
        const QJsonObject colors = t.value("colors").toObject();
        for (auto it = colors.begin(); it != colors.end(); ++it)
            c.colors.insert(it.key(), QColor(it.value().toString()));
        for (const QJsonValue &w : t.value("warnings").toArray())
            c.warnings << w.toString();
        if (!c.slug.isEmpty())
            out.themes << c;
    }
    return out;
}

void DemoOrigamiClient::searchCatalog(const QString &query, const QString &hue, int page, bool refresh) {
    calls << QStringLiteral("searchCatalog %1|%2|%3%4").arg(query, hue).arg(page).arg(refresh ? " refresh" : "");
    if (demoCatalog.isEmpty()) {
        const struct {
            const char *slug, *name, *author, *hue, *bg, *fg, *accent;
            int stars;
            bool warn;
        } made[] = {
            {"calm-sea", "Calm Sea", "sam", "blue", "#0f1b2a", "#d6e4f0", "#5aa0e6", 412, false},
            {"ember-glow", "Ember Glow", "kit", "orange", "#1c1210", "#f1dccb", "#f08a3c", 280, true},
            {"paper-fern", "Paper Fern", "ada", "green", "#f4f1e8", "#2c3328", "#5b8a3a", 196, false},
            {"night-orchid", "Night Orchid", "lee", "purple", "#17121f", "#e6dcf2", "#b077e0", 133, false},
            {"salt-flat", "Salt Flat", "noa", "grey", "#eceef0", "#2a2e33", "#6b7580", 88, false},
            {"red-dune", "Red Dune", "ray", "red", "#22100f", "#f2d6cf", "#e05a47", 61, false},
        };
        for (const auto &m : made) {
            CatalogTheme t;
            t.slug = m.slug;
            t.id = m.slug;
            t.name = m.name;
            t.author = m.author;
            t.hue = m.hue;
            t.stars = m.stars;
            t.description = QStringLiteral("A made-up theme for the demo.");
            t.repository = QStringLiteral("https://github.com/%1/omarchy-%2-theme").arg(m.author, m.slug);
            t.colors = {{"background", QColor(m.bg)}, {"foreground", QColor(m.fg)}, {"accent", QColor(m.accent)},
                        {"color1", QColor("#e06c75")}, {"color2", QColor("#98c379")}, {"color3", QColor("#e5c07b")},
                        {"color4", QColor("#61afef")}, {"color5", QColor("#c678dd")}};
            if (m.warn)
                t.warnings << QStringLiteral("suspicious file: install.sh");
            demoCatalog << t;
        }
    }
    CatalogPage out;
    for (const CatalogTheme &t : demoCatalog)
        if ((hue.isEmpty() || t.hue == hue) && (query.isEmpty() || t.name.contains(query, Qt::CaseInsensitive)))
            out.themes << t;
    out.total = out.themes.size();
    emit catalogFound(out, page > 1);
}

void DemoOrigamiClient::searchPalettes(const QString &source, const QString &query, const QString &hue, int page) {
    calls << QStringLiteral("searchPalettes %1 %2|%3|%4").arg(source, query, hue).arg(page);
    // Made-up palettes, named for the demo.
    const struct {
        const char *name, *author, *hue, *bg, *fg, *accent;
    } made[] = {
        {"Harbour Fog", "sam", "blue", "#1b222b", "#d3dae3", "#6f9fd8"},
        {"Moss Paper", "ada", "green", "#f3f1e6", "#2f3a2c", "#5f8f45"},
        {"Plum Ink", "lee", "purple", "#1d1624", "#e3d8ee", "#a678d8"},
        {"Brick Kiln", "kit", "red", "#24130f", "#f0d8cf", "#d4573f"},
    };
    CatalogPage out;
    for (const auto &m : made) {
        CatalogTheme t;
        const QString base = QString::fromLatin1(m.name).toLower().replace(' ', '-');
        t.slug = source + ":" + base;
        t.id = (source == "tinted" ? "base16-" : "noctalia-") + base;
        t.name = m.name;
        t.author = source == "tinted" ? QString::fromLatin1(m.author) : QStringLiteral("Noctalia");
        t.hue = m.hue;
        t.description = QStringLiteral("A made-up palette for the demo.");
        t.repository = source == "tinted" ? QStringLiteral("https://github.com/tinted-theming/schemes")
                                          : QStringLiteral("https://github.com/noctalia-dev/community-palettes");
        t.colors = {{"background", QColor(m.bg)}, {"foreground", QColor(m.fg)}, {"accent", QColor(m.accent)},
                    {"color1", QColor("#d86a6a")}, {"color2", QColor("#8fbf7a")}, {"color3", QColor("#e2c072")},
                    {"color4", QColor("#6fa3d8")}, {"color5", QColor("#b48ad8")}};
        if ((hue.isEmpty() || t.hue == hue) && (query.isEmpty() || t.name.contains(query, Qt::CaseInsensitive)))
            out.themes << t;
    }
    out.total = out.themes.size();
    emit catalogFound(out, page > 1);
}

void DemoOrigamiClient::installCatalogTheme(const QString &slug, bool accepted) {
    calls << QStringLiteral("installCatalogTheme %1%2").arg(slug, accepted ? " accepted" : "");
    for (CatalogTheme &t : demoCatalog)
        if (t.slug == slug) {
            if (!t.warnings.isEmpty() && !accepted) {
                emit catalogThemeDone(slug, true, false, QStringLiteral("it does more than set colours"));
                return;
            }
            t.installed = true;
        }
    emit catalogThemeDone(slug, true, true, {});
}

void DemoOrigamiClient::removeCatalogTheme(const QString &slug) {
    calls << QStringLiteral("removeCatalogTheme %1").arg(slug);
    for (CatalogTheme &t : demoCatalog)
        if (t.slug == slug)
            t.installed = false;
    emit catalogThemeDone(slug, false, true, {});
}

void DemoOrigamiClient::setDemoLiquid(const QString &state, bool canRebuild) {
    LiquidStatus s;
    s.state = state;
    s.running = s.installed = QStringLiteral("0.57.2");
    s.builtFor = state == "stale" ? QStringLiteral("0.56.1") : state == "unknown" ? QString() : s.running;
    if (state == "restart")
        s.installed = QStringLiteral("0.58.0");
    s.canRebuild = canRebuild;
    if (!canRebuild)
        s.missing << QStringLiteral("Hyprland's headers (pkg-config hyprland)");
    setLiquid(s);
}

void DemoOrigamiClient::rebuildLiquid() {
    calls << QStringLiteral("rebuildLiquid");
    LiquidStatus s = liquid();
    s.rebuilding = true;
    setLiquid(s);
    if (liquidRebuildsAtOnce) {
        s.rebuilding = false;
        s.state = QStringLiteral("ready");
        s.builtFor = s.installed;
        setLiquid(s);
        emit liquidRebuilt(true, {});
    }
}

void DemoOrigamiClient::migrateOmagami() {
    calls << QStringLiteral("migrateOmagami");
    setOmagamiPending(false);
    emit omagamiMigrated(true, {QStringLiteral("brought over glass on"), QStringLiteral("brought over blur 50 → frost 20")}, {});
}

void DemoOrigamiClient::searchMoving(const QString &provider, const QString &query, int page) {
    calls << QStringLiteral("searchMoving %1 %2 %3").arg(provider, query).arg(page);
    if (provider.startsWith("pexels") && !hasPexelsKey()) {
        emit movingProblem(provider, QStringLiteral("Pexels needs your free API key, from pexels.com/api"));
        return;
    }
    // Made-up clips, their stills drawn like the demo's pictures.
    static const char *names[] = {"Rain on Glass", "Northern Lights", "Ocean Swell", "Lantern Street", "Slow Clouds", "Ember Field"};
    QList<MovingClip> clips;
    const QList<Wallpaper> stills = demoWallpapers(page);
    for (int i = 0; i < 6 && i < stills.size(); ++i)
        clips.append({provider, QString::number(1000 * page + i), QString::fromLatin1(names[i]),
                      QStringLiteral("https://example.com/%1").arg(i), stills[i].thumb, {}});
    emit movingFound(provider, clips, page > 1);
}

void DemoOrigamiClient::setMoving(const QString &provider, const QString &id) {
    calls << "setMoving " + provider + " " + id;
    emit wallpaperSet(provider + "-" + id, true, {});
}

void DemoOrigamiClient::setPexelsKey(const QString &key) {
    calls << QStringLiteral("setPexelsKey");
    setHasPexelsKey(!key.trimmed().isEmpty());
}

void DemoOrigamiClient::refreshChoice(const QString &kind) {
    Choice c;
    if (kind == "font") {
        c.options = {"Adwaita Mono", "iA Writer Mono S", "JetBrainsMono Nerd Font", "Liberation Mono"};
        c.current = demoFont;
    } else {
        c.options = {"Arcade", "Original", "Papercraft"};
        c.current = demoIcons;
    }
    emit choiceFound(kind, c);
}

void DemoOrigamiClient::setChoice(const QString &kind, const QString &name) {
    calls << "setChoice " + kind + " " + name;
    (kind == "font" ? demoFont : demoIcons) = name;
    emit choiceDone(kind, true, {});
    refreshChoice(kind);
}

void DemoOrigamiClient::refreshProfiles() {
    if (profiles().isEmpty() && !calls.contains("forgetProfile Evening"))
        setProfiles({"Evening", "Work Desk"});
}

void DemoOrigamiClient::saveProfile(const QString &name) {
    calls << "saveProfile " + name;
    QStringList p = profiles();
    if (!p.contains(name))
        p << name;
    p.sort();
    setProfiles(p);
    emit profileDone("save", name, true, {});
}

void DemoOrigamiClient::loadProfile(const QString &name) {
    calls << "loadProfile " + name;
    emit profileDone("load", name, true, {});
}

void DemoOrigamiClient::forgetProfile(const QString &name) {
    calls << "forgetProfile " + name;
    QStringList p = profiles();
    p.removeAll(name);
    setProfiles(p);
    emit profileDone("forget", name, true, {});
}

void DemoOrigamiClient::refreshLogin() {}

void DemoOrigamiClient::setLogin(bool on) {
    calls << QStringLiteral("setLogin %1").arg(on);
    LoginStatus l = login();
    l.active = on;
    setLoginStatus(l);
    emit loginDone(on, true, {});
}

void DemoOrigamiClient::refreshShortcuts() {}

void DemoOrigamiClient::applyShortcuts(const QMap<QString, QString> &changes) {
    QList<ShortcutEntry> list = shortcuts();
    for (auto it = changes.cbegin(); it != changes.cend(); ++it) {
        calls << QStringLiteral("applyShortcut %1=%2").arg(it.key(), it.value());
        for (ShortcutEntry &e : list) {
            if (e.id == it.key()) {
                e.keys = it.value();
                e.modified = (e.keys != e.defaultKeys);
            }
        }
    }
    setShortcuts(list);
    emit shortcutsDone(true, {});
}

void DemoOrigamiClient::resetShortcuts() {
    calls << QStringLiteral("resetShortcuts");
    QList<ShortcutEntry> list = shortcuts();
    for (ShortcutEntry &e : list) {
        e.keys = e.defaultKeys;
        e.modified = false;
    }
    setShortcuts(list);
    emit shortcutsDone(true, {});
}

void DemoOrigamiClient::setShortcutCapture(bool on) {
    calls << QStringLiteral("captureShortcuts %1").arg(on ? "on" : "off");
}

// Default fallbacks on OrigamiClient (used by DemoOrigamiClient & tests).
void OrigamiClient::readThemeDraft(const QString &id, std::function<void(const ThemeDraft &, const QString &)> done) {
    ThemeDraft d;
    d.id = id;
    d.name = id;
    d.editable = true;
    for (const Theme &t : m_themes.list) {
        if (t.id == id) {
            d.name = t.name;
            d.light = t.light;
            for (auto it = t.colors.constBegin(); it != t.colors.constEnd(); ++it)
                d.colors.insert(it.key(), it.value().name(QColor::HexRgb).toLower());
            break;
        }
    }
    if (done)
        done(d, {});
}

void OrigamiClient::saveCustomTheme(const ThemeDraft &draft, bool) {
    emit customThemeSaved(draft.id.isEmpty() ? draft.name.toLower().replace(' ', '-') : draft.id, true, {});
}

void OrigamiClient::makeThemeFromFiles(const QString &name, const QStringList &, bool, bool) {
    emit themeMade(name.toLower().replace(' ', '-'), true, {});
}

void OrigamiClient::removeMatugen() {
    setMatugenRemovable(false);
    emit matugenRemoved(true, {});
}

void OrigamiClient::forkTheme(const QString &sourceId, const QString &) {
    emit themeForked(sourceId + "-custom", true, {});
}

void OrigamiClient::deleteUserTheme(const QString &, std::function<void(bool, const QString &)> done) {
    if (done)
        done(true, {});
}

void OrigamiClient::extractPalette(const QString &, bool light, const QString &, int) {
    QMap<QString, QString> p;
    p["mode"] = light ? "light" : "dark";
    p["background"] = light ? "#f5f5f7" : "#141720";
    p["foreground"] = light ? "#1a1d26" : "#e6e9f2";
    p["accent"] = light ? "#2563eb" : "#7aa2f7";
    emit paletteExtracted(p, true, {});
}

void OrigamiClient::convertBase16(const QString &, std::function<void(const QString &, const QString &)> done) {
    if (done)
        done(QStringLiteral("imported-base16"), {});
}

void OrigamiClient::setSourceEnabled(const QString &id, bool enabled) {
    for (WallpaperSourceInfo &s : m_sources)
        if (s.id == id)
            s.enabled = enabled;
    emit sourcesChanged();
}

void OrigamiClient::setSourceConfig(const QString &, const QVariantMap &) { emit sourceActionDone(true, {}); }
void OrigamiClient::clearSourceCredentials(const QString &) { emit sourceActionDone(true, {}); }
void OrigamiClient::addCustomSource(const QString &, const QString &, const QString &) { emit sourceActionDone(true, {}); }
void OrigamiClient::removeCustomSource(const QString &) { emit sourceActionDone(true, {}); }
void OrigamiClient::testSource(const QString &id) {
    emit sourceTested({id, QStringLiteral("ready"), QStringLiteral("Ready"), true, 42});
}
void OrigamiClient::discoverSearch(const DiscoverQuery &, bool more) {
    emit discoverFound({}, more);
}
void OrigamiClient::discoverSave(const QString &, const QString &, const QString &) { emit wallpaperSaved(); }
void OrigamiClient::discoverApply(const QString &, const QString &id, const QString &) { emit wallpaperSet(id, true, {}); }

// Real D-Bus implementations for Theme Studio & Unified Aggregators.
void DBusOrigamiClient::readThemeDraft(const QString &id, std::function<void(const ThemeDraft &, const QString &)> done) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "ReadThemeDraft");
    msg.setArguments({id});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [done](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError()) {
            if (done) done({}, reply.error().message());
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(reply.value().toUtf8()).object();
        ThemeDraft d;
        d.id = o["id"].toString();
        d.name = o["name"].toString();
        d.light = o["light"].toBool();
        d.editable = o["editable"].toBool();
        const QJsonObject cols = o["colors"].toObject();
        for (auto it = cols.constBegin(); it != cols.constEnd(); ++it)
            d.colors.insert(it.key(), it.value().toString());
        for (const QJsonValue &b : o["backgrounds"].toArray())
            d.backgrounds.append(b.toString());
        if (done) done(d, {});
    });
}

void DBusOrigamiClient::saveCustomTheme(const ThemeDraft &draft, bool apply) {
    QJsonObject o;
    o["name"] = draft.name;
    if (!draft.id.isEmpty())
        o["id"] = draft.id;
    o["light"] = draft.light;
    o["apply"] = apply;
    QJsonObject cols;
    for (auto it = draft.colors.constBegin(); it != draft.colors.constEnd(); ++it)
        cols.insert(it.key(), it.value());
    o["colors"] = cols;
    QJsonArray bgs;
    for (const QString &b : draft.backgrounds)
        bgs.append(b);
    o["backgrounds"] = bgs;
    wallpaperCall("SaveCustomTheme", {QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact))}, "custom-theme");
}

void DBusOrigamiClient::makeThemeFromFiles(const QString &name, const QStringList &files, bool light, bool putOn) {
    if (m_makingTheme)
        return;
    m_makingTheme = true;
    wallpaperCall("MakeThemeFromFiles", {name, files, light, putOn}, "theme-from-files");
}

void DBusOrigamiClient::refreshWallpaperEngineStatus() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "WallpaperEngineStatus");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 6000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError())
            return;
        const QJsonObject o = QJsonDocument::fromJson(reply.value().toUtf8()).object();
        WallpaperEngineStatus st;
        st.steamInstalled = o["steamInstalled"].toBool();
        st.steamSignedIn = o["steamSignedIn"].toBool();
        st.steamRunning = o["steamRunning"].toBool();
        st.personaName = o["personaName"].toString();
        st.owned = o["owned"].toBool();
        st.installed = o["installed"].toBool();
        st.hasSceneRunner = o["hasSceneRunner"].toBool();
        st.runner = o["runner"].toString();
        st.workshopCount = o["workshopCount"].toInt();
        st.videoCount = o["videoCount"].toInt();
        st.sceneCount = o["sceneCount"].toInt();
        st.activeId = o["activeId"].toString();
        st.summary = o["summary"].toString();
        setWallpaperEngineStatus(st);
    });
}

void DBusOrigamiClient::refreshMatugenRemovable() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kColors, "MatugenInstalledByOrigami");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 3000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<bool> reply = *w;
        if (!reply.isError())
            setMatugenRemovable(reply.value());
    });
}

void DBusOrigamiClient::removeMatugen() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kColors, "RemoveMatugen");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 120000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<bool> reply = *w;
        const bool ok = !reply.isError();
        if (ok) {
            setMatugenRemovable(false);
            refreshColors();
        }
        emit matugenRemoved(ok, ok ? QString() : reply.error().message());
    });
}

void DBusOrigamiClient::forkTheme(const QString &sourceId, const QString &newName) {
    wallpaperCall("ForkTheme", {sourceId, newName}, "fork-theme");
}

void DBusOrigamiClient::deleteUserTheme(const QString &id, std::function<void(bool, const QString &)> done) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "DeleteUserTheme");
    msg.setArguments({id});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, done](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const bool ok = !w->isError();
        if (ok) refreshThemes();
        if (done) done(ok, ok ? QString() : w->error().message());
    });
}

void DBusOrigamiClient::extractPalette(const QString &image, bool light, const QString &scheme, int sourceIndex) {
    wallpaperCall("ExtractPalette", {image, light, scheme, uint(qBound(0, sourceIndex, 3))}, "extract-palette");
}

void DBusOrigamiClient::convertBase16(const QString &file, std::function<void(const QString &, const QString &)> done) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "ConvertBase16");
    msg.setArguments({file});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 10000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, done](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError()) {
            if (done) done({}, reply.error().message());
        } else {
            refreshThemes();
            if (done) done(reply.value(), {});
        }
    });
}

void DBusOrigamiClient::refreshSources() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "ListSources");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError())
            return;
        QList<WallpaperSourceInfo> out;
        for (const QJsonValue &v : QJsonDocument::fromJson(reply.value().toUtf8()).array()) {
            const QJsonObject o = v.toObject();
            WallpaperSourceInfo s;
            s.id = o["id"].toString();
            s.name = o["name"].toString();
            s.description = o["description"].toString();
            s.media = o["media"].toString();
            s.kind = o["kind"].toString();
            s.enabled = o["enabled"].toBool();
            s.authKind = o["auth_kind"].toString();
            s.hasKey = o["has_key"].toBool();
            s.username = o["username"].toString();
            s.keyUrl = o["key_url"].toString();
            s.optionLabel = o["option_label"].toString();
            s.optionValue = o["option_value"].toString();
            s.custom = o["custom"].toBool();
            s.location = o["location"].toString();
            out.append(s);
        }
        setWallpaperSources(out);
    });
}

void DBusOrigamiClient::setSourceEnabled(const QString &id, bool enabled) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "SetSourceEnabled");
    msg.setArguments({id, enabled});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        emit sourceActionDone(!w->isError(), w->isError() ? w->error().message() : QString());
        refreshSources();
    });
}

void DBusOrigamiClient::setSourceConfig(const QString &id, const QVariantMap &payload) {
    const QString json = QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(payload)).toJson(QJsonDocument::Compact));
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "SetSourceConfig");
    msg.setArguments({id, json});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        emit sourceActionDone(!w->isError(), w->isError() ? w->error().message() : QString());
        refreshSources();
        refreshWallhavenAccount();
    });
}

void DBusOrigamiClient::clearSourceCredentials(const QString &id) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "ClearSourceCredentials");
    msg.setArguments({id});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        emit sourceActionDone(!w->isError(), w->isError() ? w->error().message() : QString());
        refreshSources();
        refreshWallhavenAccount();
    });
}

void DBusOrigamiClient::addCustomSource(const QString &name, const QString &kind, const QString &location) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "AddCustomSource");
    msg.setArguments({name, kind, location});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        emit sourceActionDone(!w->isError(), w->isError() ? w->error().message() : QString());
        refreshSources();
    });
}

void DBusOrigamiClient::removeCustomSource(const QString &id) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kWallpapers, "RemoveCustomSource");
    msg.setArguments({id});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        emit sourceActionDone(!w->isError(), w->isError() ? w->error().message() : QString());
        refreshSources();
    });
}

void DBusOrigamiClient::testSource(const QString &id) {
    wallpaperCall("TestSource", {id}, "test-source");
}

void DBusOrigamiClient::discoverSearch(const DiscoverQuery &q, bool more) {
    QJsonObject o;
    o["source"] = q.source;
    o["media"] = q.media;
    o["query"] = q.query;
    o["sort"] = q.sort;
    o["categories"] = q.categories;
    o["atleast"] = q.atleast;
    o["ratios"] = q.ratios;
    o["color"] = q.color;
    o["page"] = qMax(1, q.page);
    o["seed"] = q.seed;
    wallpaperCall("DiscoverSearch", {QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact))},
                  more ? "discover-more" : "discover");
}

void DBusOrigamiClient::discoverSave(const QString &source, const QString &id, const QString &downloadUrl) {
    if (!settingWallpaper().isEmpty())
        return;
    setSettingWallpaper(source + "-" + id);
    wallpaperCall("DiscoverSave", {source, id, downloadUrl}, "save");
}

void DBusOrigamiClient::discoverApply(const QString &source, const QString &id, const QString &downloadUrl) {
    if (!settingWallpaper().isEmpty())
        return;
    setSettingWallpaper(source + "-" + id);
    wallpaperCall("DiscoverApply", {source, id, downloadUrl}, "set:" + source + "-" + id);
}

void DBusOrigamiClient::refreshManagedApps() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kApps, "List");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 15000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError())
            return;
        const QJsonDocument doc = QJsonDocument::fromJson(reply.value().toUtf8());
        if (!doc.isArray())
            return;
        QList<ManagedApp> list;
        for (const QJsonValue &v : doc.array()) {
            const QJsonObject o = v.toObject();
            ManagedApp a;
            a.id = o.value("id").toString();
            a.name = o.value("name").toString();
            a.kind = o.value("kind").toString();
            a.target = o.value("target").toString();
            a.detail = o.value("detail").toString();
            a.icon = o.value("icon").toString();
            a.desktopPath = o.value("desktop_path").toString();
            a.isProtected = o.value("protected").toBool();
            if (!a.id.isEmpty() && !a.name.isEmpty())
                list.append(a);
        }
        setManagedApps(list);
    });
}

void DBusOrigamiClient::bulkRemoveApps(const QList<ManagedApp> &items) {
    QJsonArray arr;
    for (const ManagedApp &a : items) {
        QJsonObject o;
        o["id"] = a.id;
        o["kind"] = a.kind;
        o["target"] = a.target;
        o["desktop_path"] = a.desktopPath;
        arr.append(o);
    }
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kApps, "BulkRemove");
    msg.setArguments({QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact))});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            emit appsRemoved(false, w->error().message());
    });
}

void DBusOrigamiClient::onAppsRemoved(bool ok, const QString &summary, const QString &) {
    refreshManagedApps();
    emit appsRemoved(ok, summary);
}

void DemoOrigamiClient::refreshManagedApps() {
    if (m_managedApps.isEmpty()) {
        setManagedApps({
            {"webapp:youtube", "YouTube", "webapp", "YouTube", "https://youtube.com", "youtube", "/demo/YouTube.desktop", false},
            {"webapp:gmail", "Gmail", "webapp", "Gmail", "https://mail.google.com", "gmail", "/demo/Gmail.desktop", false},
            {"pkg:firefox", "Firefox", "app", "firefox", "firefox", "firefox", "/usr/share/applications/firefox.desktop", false},
            {"pkg:vlc", "VLC Media Player", "app", "vlc", "vlc", "vlc", "/usr/share/applications/vlc.desktop", false},
            {"pkg:hyprland", "Hyprland", "app", "hyprland", "hyprland", "wayland", "/usr/share/applications/hyprland.desktop", true},
        });
    }
}

void DemoOrigamiClient::bulkRemoveApps(const QList<ManagedApp> &items) {
    QSet<QString> ids;
    for (const ManagedApp &a : items) {
        if (!a.isProtected) {
            ids.insert(a.id);
            calls << QStringLiteral("removeApp %1").arg(a.id);
        }
    }
    QList<ManagedApp> kept;
    for (const ManagedApp &a : m_managedApps) {
        if (!ids.contains(a.id))
            kept.append(a);
    }
    setManagedApps(kept);
    emit appsRemoved(true, QStringLiteral("Removed %1 item(s).").arg(ids.size()));
}

#ifdef ORIGAMI_DEV_BUILD
void DBusOrigamiClient::refreshAiModels() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kAi, "Models");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 20000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError()) {
            emit aiModelsChanged();
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(reply.value().toUtf8());
        if (!doc.isArray()) {
            emit aiModelsChanged();
            return;
        }
        QList<AiModel> list;
        for (const QJsonValue &v : doc.array()) {
            const QJsonObject o = v.toObject();
            AiModel m;
            m.id = o.value("id").toString();
            m.provider = o.value("provider").toString();
            m.model = o.value("model").toString();
            m.label = o.value("label").toString();
            m.detail = o.value("detail").toString();
            if (!m.id.isEmpty() && !m.model.isEmpty())
                list.append(m);
        }
        setAiModels(list);
    });
}

void DBusOrigamiClient::refreshAiContext(bool includeDesktop, bool includeCodebase) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kAi, "ContextSnapshot");
    msg.setArguments({includeDesktop, includeCodebase});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 15000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError())
            return;
        const QJsonObject o = QJsonDocument::fromJson(reply.value().toUtf8()).object();
        AiContext c;
        c.summary = o.value("summary").toString();
        c.theme = o.value("theme").toString();
        c.branch = o.value("branch").toString();
        c.repoPath = o.value("repo_path").toString();
        c.displays = o.value("displays").toInt();
        c.windows = o.value("windows").toInt();
        c.apps = o.value("apps").toInt();
        setAiContext(c);
    });
}

void DBusOrigamiClient::sendAiPrompt(const QString &requestId, const QString &provider, const QString &model,
                                     const QString &prompt, const QList<AiTurn> &history,
                                     bool includeDesktop, bool includeCodebase,
                                     const QStringList &images) {
    QJsonArray hist;
    for (const auto &t : history) {
        QJsonObject o;
        o["role"] = t.role;
        o["content"] = t.content;
        if (!t.images.isEmpty())
            o["images"] = QJsonArray::fromStringList(t.images);
        hist.append(o);
    }
    QJsonObject req;
    req["request_id"] = requestId;
    req["provider"] = provider;
    req["model"] = model;
    req["prompt"] = prompt;
    req["history"] = hist;
    req["include_desktop"] = includeDesktop;
    req["include_codebase"] = includeCodebase;
    if (!images.isEmpty())
        req["images"] = QJsonArray::fromStringList(images);

    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kAi, "Prompt");
    msg.setArguments({QString::fromUtf8(QJsonDocument(req).toJson(QJsonDocument::Compact))});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 10000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, requestId, provider, model](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError()) {
            AiReply r;
            r.requestId = requestId;
            r.provider = provider;
            r.model = model;
            r.ok = false;
            r.error = w->error().message();
            emit aiPromptFinished(r);
        }
    });
}

void DBusOrigamiClient::cancelAiPrompt(const QString &requestId) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kAi, "Cancel");
    msg.setArguments({requestId});
    QDBusConnection::sessionBus().asyncCall(msg, 3000);
}

void DBusOrigamiClient::applyAiActions(const QList<AiAction> &actions,
                                       std::function<void(bool ok, const QString &summary, bool reloadSettings)> done) {
    QJsonArray arr;
    for (const auto &a : actions) {
        const QJsonObject o = QJsonDocument::fromJson(a.rawJson.toUtf8()).object();
        if (!o.isEmpty())
            arr.append(o);
    }
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kAi, "ApplyActions");
    msg.setArguments({QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact))});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 300000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this, done](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError()) {
            if (done)
                done(false, reply.error().message(), false);
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(reply.value().toUtf8()).object();
        const bool ok = o.value("ok").toBool();
        const QString summary = o.value("summary").toString();
        const bool reload = o.value("reload_settings").toBool();
        refreshModules();
        refreshThemes();
        if (done)
            done(ok, summary, reload);
    });
}

void DBusOrigamiClient::applyDevUpdate(qint64 appPid, const QString &page,
                                       std::function<void(bool ok, const QString &error)> done) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kAi, "ApplyDevUpdate");
    msg.setArguments({QVariant::fromValue<qlonglong>(appPid), page});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 10000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [done](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError()) {
            if (done)
                done(false, reply.error().message());
            return;
        }
        if (done)
            done(true, {});
    });
}

void DBusOrigamiClient::refreshGithubStatus() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kAi, "GithubStatus");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 8000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QString> reply = *w;
        if (reply.isError())
            return;
        const QJsonObject o = QJsonDocument::fromJson(reply.value().toUtf8()).object();
        GithubStatus st;
        st.cliAvailable = o.value("cli_available").toBool();
        st.loggedIn = o.value("logged_in").toBool();
        st.repoFound = o.value("repo_found").toBool();
        st.dirty = o.value("dirty").toBool();
        st.account = o.value("account").toString();
        st.branch = o.value("branch").toString();
        setGithubStatus(st);
    });
}

void DBusOrigamiClient::startGithubLogin() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kAi, "GithubLogin");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 10000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            emit githubAuthFinished(false, {}, w->error().message());
    });
}

void DBusOrigamiClient::logoutGithub() {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kAi, "GithubLogout");
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 10000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        refreshGithubStatus();
    });
}

void DBusOrigamiClient::pushOrigamiMain(const QString &commitHint) {
    QDBusMessage msg = QDBusMessage::createMethodCall(kService, kPath, kAi, "PushMain");
    msg.setArguments({commitHint});
    auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 10000), this);
    connect(watch, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError())
            emit githubPushFinished(false, {}, {}, w->error().message());
    });
}

void DBusOrigamiClient::onGithubAuthCode(const QString &code, const QString &url) {
    emit githubAuthCode(code, url);
}

void DBusOrigamiClient::onGithubAuthFinished(bool ok, const QString &account, const QString &error) {
    if (ok) {
        GithubStatus st = m_githubStatus;
        st.cliAvailable = true;
        st.loggedIn = true;
        st.account = account;
        setGithubStatus(st);
    }
    refreshGithubStatus();
    emit githubAuthFinished(ok, account, error);
}

void DBusOrigamiClient::onGithubPushProgress(const QString &line) {
    emit githubPushProgress(line);
}

void DBusOrigamiClient::onGithubPushFinished(bool ok, const QString &commit, const QString &summary, const QString &error) {
    refreshGithubStatus();
    emit githubPushFinished(ok, commit, summary, error);
}

void DBusOrigamiClient::onAiPromptProgress(const QString &requestId, const QString &line) {
    emit aiPromptProgress(requestId, line);
}

void DBusOrigamiClient::onAiPromptFinished(const QString &requestId, bool ok, const QString &replyJson) {
    const QJsonObject o = QJsonDocument::fromJson(replyJson.toUtf8()).object();
    AiReply r;
    r.requestId = requestId;
    r.ok = ok && o.value("ok").toBool(ok);
    r.provider = o.value("provider").toString();
    r.model = o.value("model").toString();
    r.reply = o.value("reply").toString();
    r.error = o.value("error").toString();
    r.elapsedMs = o.value("elapsed_ms").toInteger();
    r.contextSummary = o.value("context_summary").toString();
    r.devRebuildReady = o.value("dev_rebuild_ready").toBool();
    r.devRebuildNote = o.value("dev_rebuild_note").toString();
    for (const QJsonValue &v : o.value("actions").toArray()) {
        const QJsonObject ao = v.toObject();
        AiAction a;
        a.kind = ao.value("type").toString();
        a.label = ao.value("label").toString();
        a.rawJson = QString::fromUtf8(QJsonDocument(ao).toJson(QJsonDocument::Compact));
        r.actions.append(a);
    }
    emit aiPromptFinished(r);
}

void DemoOrigamiClient::refreshAiModels() {
    setAiModels({
        {"agy:gemini-4-neon-medium", "agy", "gemini-4-neon-medium", "Gemini 4 Neon (Medium)", "Antigravity CLI"},
        {"claude:sonnet", "claude", "sonnet", "Claude Sonnet (latest)", "Claude Code CLI"},
        {"codex:gpt-5.4", "codex", "gpt-5.4", "GPT-5.4", "Codex CLI"},
        {"ollama:qwen2.5-coder:14b", "ollama", "qwen2.5-coder:14b", "qwen2.5-coder:14b", "Local Ollama · 14B"},
    });
}

void DemoOrigamiClient::refreshAiContext(bool includeDesktop, bool includeCodebase) {
    AiContext c;
    c.theme = QStringLiteral("tokyo-night");
    c.displays = 2;
    c.windows = 4;
    c.apps = 5;
    c.branch = includeCodebase ? QStringLiteral("dev") : QString();
    c.repoPath = includeCodebase ? QStringLiteral("/demo/Origami") : QString();
    QStringList parts;
    if (includeDesktop)
        parts << QStringLiteral("Theme: tokyo-night") << QStringLiteral("2 displays") << QStringLiteral("4 windows");
    if (includeCodebase)
        parts << QStringLiteral("branch: dev");
    c.summary = parts.isEmpty() ? QStringLiteral("No context attached") : parts.join(QStringLiteral(" · "));
    setAiContext(c);
}

void DemoOrigamiClient::sendAiPrompt(const QString &requestId, const QString &provider, const QString &model,
                                     const QString &prompt, const QList<AiTurn> &,
                                     bool, bool, const QStringList &images) {
    calls << QStringLiteral("aiPrompt %1:%2 %3").arg(provider, model, prompt);
    lastAiRequestId = requestId;
    lastAiImages = images;
    if (!aiAutoComplete)
        return;
    AiReply r;
    r.requestId = requestId;
    r.ok = true;
    r.provider = provider;
    r.model = model;
    r.elapsedMs = 420;
    r.contextSummary = m_aiContext.summary;
    r.reply = QStringLiteral("Demo reply from %1 (%2) for: %3").arg(model, provider, prompt);
    r.devRebuildReady = aiDemoRebuildReady;
    if (aiDemoRebuildReady)
        r.devRebuildNote = QStringLiteral("Installing & relaunching Origami Dev…");
    if (prompt.contains(QStringLiteral("floating"), Qt::CaseInsensitive)) {
        AiAction a;
        a.kind = QStringLiteral("set_setting");
        a.label = QStringLiteral("Switch Frames to Floating first");
        a.rawJson = QStringLiteral(R"({"type":"set_setting","label":"Switch Frames to Floating first","key":"frames.mode","value":"floating"})");
        r.actions.append(a);
    }
    emit aiPromptFinished(r);
}

void DemoOrigamiClient::cancelAiPrompt(const QString &requestId) {
    calls << QStringLiteral("aiCancel %1").arg(requestId);
}

void DemoOrigamiClient::applyAiActions(const QList<AiAction> &actions,
                                       std::function<void(bool ok, const QString &summary, bool reloadSettings)> done) {
    for (const auto &a : actions)
        calls << QStringLiteral("aiAction %1").arg(a.kind);
    if (done)
        done(true, QStringLiteral("Applied %1 action(s).").arg(actions.size()), true);
}

void DemoOrigamiClient::applyDevUpdate(qint64 appPid, const QString &page,
                                       std::function<void(bool ok, const QString &error)> done) {
    Q_UNUSED(appPid);
    calls << QStringLiteral("aiDevUpdate %1").arg(page);
    if (done)
        done(true, {});
}

void DemoOrigamiClient::refreshGithubStatus() {
    GithubStatus st;
    st.cliAvailable = true;
    st.loggedIn = demoGithubLoggedIn;
    st.account = demoGithubLoggedIn ? demoGithubAccount : QString();
    st.repoFound = true;
    st.branch = QStringLiteral("dev");
    st.dirty = true;
    setGithubStatus(st);
}

void DemoOrigamiClient::startGithubLogin() {
    calls << QStringLiteral("ghLogin");
    emit githubAuthCode(QStringLiteral("DEMO-1234"), QStringLiteral("https://github.com/login/device"));
    demoGithubLoggedIn = true;
    refreshGithubStatus();
    emit githubAuthFinished(true, demoGithubAccount, {});
}

void DemoOrigamiClient::logoutGithub() {
    calls << QStringLiteral("ghLogout");
    demoGithubLoggedIn = false;
    refreshGithubStatus();
}

void DemoOrigamiClient::pushOrigamiMain(const QString &commitHint) {
    calls << QStringLiteral("ghPushMain %1").arg(commitHint);
    emit githubPushProgress(QStringLiteral("Pushing to origin/main…"));
    emit githubPushFinished(true, QStringLiteral("abc1234"), QStringLiteral("Pushed abc1234 to origin/main."), {});
}
#endif
