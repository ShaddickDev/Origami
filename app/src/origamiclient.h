#pragma once

#include <QDBusServiceWatcher>
#include <QColor>
#include <QDateTime>
#include <QElapsedTimer>
#include <QMap>
#include <QList>
#include <QObject>
#include <QRect>
#include <QStringList>
#include <functional>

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
    struct Theme {
        QString id, name;
        bool current = false, light = false, user = false;
        QMap<QString, QColor> colors;
        QString preview;
        QColor color(const QString &key, const QColor &fallback = {}) const { return colors.value(key, fallback); }
    };
    struct Themes {
        bool omarchy = false;
        QString current;
        QList<Theme> list;
    };
    // A display, as Omarchy's monitor panel sees it.
    struct Display {
        QString name, make, model;
        bool focused = false;
        int width = 0, height = 0, x = 0, y = 0, transform = 0;
        double refresh = 0, scale = 1;
        QStringList modes;
        // Its size in the layout: after scale and a quarter turn.
        QSize logical() const;
        QString mode() const;
    };
    // A Wallhaven picture, as origamid's Wallpapers1 has it.
    struct Wallpaper {
        QString id, page, thumb, saved;
        int width = 0, height = 0;
        QStringList colors;
    };
    struct WallpaperPage {
        int page = 1, lastPage = 1;
        qint64 total = 0;
        QString seed;
        QList<Wallpaper> wallpapers;
    };
    struct SavedWallpaper {
        QString id, file, page;
        bool current = false;
        QString thumb;
        QString previewPath() const { return thumb.isEmpty() ? file : thumb; }
    };
    // Fonts or icon sets Omarchy has, and the one in use.
    struct Choice {
        QStringList options;
        QString current;
    };
    // A moving wallpaper from MotionBGs or Pexels.
    struct MovingClip {
        QString provider, id, title, page, thumb, saved;
    };
    struct WallhavenCollection {
        qint64 id = 0;
        QString label;
        qint64 count = 0;
    };
    // A community theme from omarchytheme.com's catalog.
    struct CatalogTheme {
        QString slug, id, name, author, description, repository, hue, preview;
        qint64 stars = 0;
        bool installed = false;
        QMap<QString, QColor> colors;
        QStringList warnings;
        QColor color(const QString &key, const QColor &fallback = {}) const { return colors.value(key, fallback); }
    };
    struct CatalogPage {
        int page = 1, lastPage = 1;
        qint64 total = 0;
        QList<CatalogTheme> themes;
    };
    // Origami Liquid against the running Hyprland, as origamid's Liquid1 says.
    struct LiquidStatus {
        // ready, missing, stale, restart or unknown; empty before the answer.
        QString state, builtFor, running, installed;
        bool canRebuild = false, rebuilding = false;
        QStringList missing;
    };
    // A custom shell Origami offers, as origamid's Shells1 List() has it.
    struct Shell {
        QString id, name, description, repo, commit, licence;
        QStringList needs, missing;
        bool fits = true, installed = false, update = false, running = false, atLogin = false;
    };
    struct Module {
        QString id, name, description;
        bool fits = true, installed = false, enabled = false;
    };
    enum class Status { Connecting, Ready, Missing };

    explicit OrigamiClient(QObject *parent = nullptr) : QObject(parent) {}

    // origamid's State() JSON.
    static State parse(const QByteArray &json, bool *ok = nullptr);
    static WallpaperPage parseWallpaperPage(const QByteArray &json, bool *ok = nullptr);
    static QList<SavedWallpaper> parseSavedWallpapers(const QByteArray &json);
    static QList<WallhavenCollection> parseCollections(const QByteArray &json);
    static CatalogPage parseCatalogPage(const QByteArray &json);
    // omarchytheme.com's themes: a page of a search, answered as catalogFound
    // or catalogProblem.
    const LiquidStatus &liquid() const { return m_liquid; }
    // An old Omagami setup waiting to be brought over.
    bool omagamiPending() const { return m_omagamiPending; }
    // Brings it over; omagamiMigrated says what came across.
    virtual void migrateOmagami() = 0;
    virtual void refreshLiquid() {}
    // Builds Liquid again for the installed Hyprland; liquidChanged follows,
    // and liquidRebuilt says how it went.
    virtual void rebuildLiquid() = 0;
    virtual void searchCatalog(const QString &query, const QString &hue, int page, bool refresh) = 0;
    // A collection's palettes ("tinted" or "noctalia"), answered like the
    // catalog; their slugs install and remove through the same calls.
    virtual void searchPalettes(const QString &source, const QString &query, const QString &hue, int page) = 0;
    // Installs one with Omarchy (which puts it on), or removes one Origami
    // installed; catalogThemeDone says how it went. A theme with warnings
    // needs `accepted`: the user was shown them.
    virtual void installCatalogTheme(const QString &slug, bool accepted) = 0;
    virtual void removeCatalogTheme(const QString &slug) = 0;
    // A search (sort: top, latest, random…) or one of the user's collections
    // (collection > 0); the answer arrives as wallpapersFound or wallpaperProblem.
    virtual void searchWallpapers(const QString &query, const QString &sort, int page, const QString &seed) = 0;
    virtual void openCollection(qint64 id, int page) = 0;
    virtual void refreshCollections() = 0;
    // Downloads it once and makes it the background; wallpaperSet says how it went.
    virtual void setWallpaper(const QString &id) = 0;
    virtual void saveWallpaper(const QString &id) = 0;
    // Moving wallpapers from "motionbgs" or "pexels": movingFound or movingProblem.
    virtual void searchMoving(const QString &provider, const QString &query, int page) = 0;
    // Downloads one and makes it the background; wallpaperSet says how it went,
    // with the id "<provider>-<id>".
    virtual void setMoving(const QString &provider, const QString &id) = 0;
    bool hasPexelsKey() const { return m_hasPexelsKey; }
    // "font" or "icons": choiceFound answers; setChoice says how it went in choiceDone.
    virtual void refreshChoice(const QString &kind) = 0;
    virtual void setChoice(const QString &kind, const QString &name) = 0;
    // The login screen: whether it's Origami's to theme, and whether it is.
    struct LoginStatus {
        bool offered = false, active = false, encrypted = false;
        QString whyNot;
    };
    struct ShortcutEntry {
        QString id, original, keys, defaultKeys, description, group, owner, source, special;
        QStringList descriptions;
        bool mouse = false, shared = false, modified = false;
    };
    const LoginStatus &login() const { return m_login; }
    const QList<ShortcutEntry> &shortcuts() const { return m_shortcuts; }
    virtual void refreshLogin() = 0;
    // Asks for admin rights; loginDone says how it went.
    virtual void setLogin(bool on) = 0;
    virtual void refreshShortcuts() {}
    virtual void applyShortcuts(const QMap<QString, QString> &changes) = 0;
    virtual void resetShortcuts() = 0;
    virtual void setShortcutCapture(bool on) = 0;
    // Whole setups, saved and loaded again; profileDone says how each went.
    const QStringList &profiles() const { return m_profiles; }
    virtual void refreshProfiles() = 0;
    virtual void saveProfile(const QString &name) = 0;
    virtual void loadProfile(const QString &name) = 0;
    virtual void forgetProfile(const QString &name) = 0;
    virtual void setPexelsKey(const QString &key) = 0;
    virtual void useSavedWallpaper(const QString &file) = 0;
    virtual void forgetWallpaper(const QString &id) = 0;
    virtual void refreshSavedWallpapers() {}
    virtual void setWallhavenAccount(const QString &username, const QString &key) = 0;
    // Folds pictures into an Omarchy theme: "collection:<id>:<name>" or
    // "downloaded". themeMade says how it went.
    virtual void makeTheme(const QString &source, bool putOn) = 0;

    // Theme Studio: create, edit, fork, delete user themes, extract Matugen palettes, or import Base16.
    struct ThemeDraft {
        QString id, name;
        bool light = false;
        bool editable = true;
        QMap<QString, QString> colors;
        QStringList backgrounds;
    };
    virtual void readThemeDraft(const QString &id, std::function<void(const ThemeDraft &, const QString &error)> done);
    virtual void saveCustomTheme(const ThemeDraft &draft, bool apply);
    virtual void makeThemeFromFiles(const QString &name, const QStringList &files, bool light, bool putOn);
    virtual void forkTheme(const QString &sourceId, const QString &newName);
    virtual void deleteUserTheme(const QString &id, std::function<void(bool ok, const QString &error)> done);
    virtual void extractPalette(const QString &image, bool light, const QString &scheme, int sourceIndex);
    virtual void convertBase16(const QString &file, std::function<void(const QString &id, const QString &error)> done);

    // Steam Wallpaper Engine native status
    struct WallpaperEngineStatus {
        bool steamInstalled = false;
        bool steamSignedIn = false;
        bool steamRunning = false;
        QString personaName;
        bool owned = false;
        bool installed = false;
        bool hasSceneRunner = false;
        QString runner;
        int workshopCount = 0;
        int videoCount = 0;
        int sceneCount = 0;
        QString activeId;
        QString summary;
    };
    const WallpaperEngineStatus &wallpaperEngineStatus() const { return m_weStatus; }
    virtual void refreshWallpaperEngineStatus() {}

    // Tracked Matugen safe removal
    bool matugenRemovable() const { return m_matugenRemovable; }
    virtual void refreshMatugenRemovable() {}
    virtual void removeMatugen();

    // Unified Wallpaper Aggregators & Discover
    struct WallpaperSourceInfo {
        QString id, name, description, media, kind, authKind, username, keyUrl, optionLabel, optionValue, location;
        bool enabled = false;
        bool hasKey = false;
        bool custom = false;
    };
    struct SourceHealth {
        QString id, state, message;
        bool ok = false;
        qint64 latencyMs = 0;
    };
    struct DiscoverItem {
        QString source, sourceName, id, media, title, page, downloadUrl, thumb, saved;
        int width = 0, height = 0;
        qint64 size = 0;
        QStringList colors;
    };
    struct DiscoverPage {
        int page = 1, lastPage = 1;
        bool hasMore = false;
        QString seed;
        QList<DiscoverItem> items;
        QStringList warnings;
    };
    struct DiscoverQuery {
        QString source, media, query, sort, categories, atleast, ratios, color, seed;
        int page = 1;
    };
    const QList<WallpaperSourceInfo> &wallpaperSources() const { return m_sources; }
    virtual void refreshSources() {}
    virtual void setSourceEnabled(const QString &id, bool enabled);
    virtual void setSourceConfig(const QString &id, const QVariantMap &payload);
    virtual void clearSourceCredentials(const QString &id);
    virtual void addCustomSource(const QString &name, const QString &kind, const QString &location);
    virtual void removeCustomSource(const QString &id);
    virtual void testSource(const QString &id);
    virtual void discoverSearch(const DiscoverQuery &q, bool more = false);
    virtual void discoverSave(const QString &source, const QString &id, const QString &downloadUrl);
    virtual void discoverApply(const QString &source, const QString &id, const QString &downloadUrl);
    bool makingTheme() const { return m_makingTheme; }
    const QList<SavedWallpaper> &savedWallpapers() const { return m_saved; }
    const QList<WallhavenCollection> &collections() const { return m_collections; }
    QString wallhavenUser() const { return m_wallhavenUser; }
    bool wallhavenKey() const { return m_wallhavenKey; }
    // The picture being downloaded and set, or empty.
    QString settingWallpaper() const { return m_settingWallpaper; }
    // Wallpaper colours: "off", "origami" or "everything".
    QString colorsMode() const { return m_colorsMode; }
    bool hasMatugen() const { return m_matugen; }
    QMap<QString, QString> colorsPalette() const { return m_colorsPalette; }
    bool colorsBusy() const { return m_colorsBusy; }
    virtual void refreshColors() {}
    // `got`: packages just installed for it (matugen).
    virtual void setColorsMode(const QString &mode, const QStringList &got) = 0;
    virtual void colorsLeftovers(std::function<void(QStringList)> done) = 0;
    // origamid's Shells1 List() JSON.
    static QList<Shell> parseShells(const QByteArray &json, bool *ok = nullptr);
    const QList<Shell> &shells() const { return m_shells; }
    Shell shell(const QString &id) const;
    // The shell being fetched, built, started or removed, or empty.
    QString busyShell() const { return m_busyShell; }
    virtual void refreshShells() {}
    // `got`: packages just installed for it, remembered so they can go with it.
    virtual void installShell(const QString &id, const QStringList &got) = 0;
    virtual void removeShell(const QString &id) = 0;
    virtual void runShell(const QString &id, bool on) = 0;
    virtual void setShellAtLogin(const QString &id, bool on) = 0;
    // Packages installed for a shell that nothing else needs, then `done`.
    virtual void shellLeftovers(const QString &id, std::function<void(QStringList)> done) = 0;
    // Installs (as dependencies) or removes packages with the distro's package
    // manager in a terminal, where the user sees it and gives their password.
    virtual void changePackages(const QStringList &packages, bool install) = 0;
    // Builds the terminal command arguments for the host's package manager
    // (`--`, `sudo`, `<pm>`, ...). Empty when unsupported (e.g. NixOS) or invalid.
    static QStringList packageManagerArgs(const QStringList &packages, bool install,
                                          const QString &osRelease = QString(),
                                          const QStringList &availableTools = {});
    // origamid's Displays() JSON.
    static QList<Display> parseDisplays(const QByteArray &json, bool *ok = nullptr);
    const QList<Display> &displays() const { return m_displays; }
    // Changes a display's "mode", "scale" or "rotation" through Omarchy.
    virtual void setDisplay(const QString &name, const QString &what, const QString &value) = 0;
    // Places displays: "NAME=XxY NAME=XxY".
    virtual void arrangeDisplays(const QString &layout) = 0;
    virtual void refreshDisplays() {}
    // origamid's Themes() JSON.
    static Themes parseThemes(const QByteArray &json, bool *ok = nullptr);

    const Themes &themes() const { return m_themes; }
    const QList<Module> &modules() const { return m_modules; }
    Module module(const QString &id) const;
    // A module being added or removed, until origamid answers.
    QString busyModule() const { return m_busyModule; }
    static QList<Module> parseModules(const QByteArray &json, bool *ok = nullptr);
    // Which theme is being put on, until Omarchy says it's done.
    QString applying() const { return m_applying; }
    // When the machine started, or invalid until origamid has said.
    QDateTime bootTime() const { return m_boot; }

    const State &state() const { return m_state; }
    Status status() const { return m_status; }
    QString problem() const { return m_problem; }
    virtual bool isDemo() const { return false; }

    // Installed desktop apps, Flatpaks, and webapps managed by origamid.
    struct ManagedApp {
        QString id, name, kind, target, detail, icon, desktopPath;
        bool isProtected = false;
    };
    const QList<ManagedApp> &managedApps() const { return m_managedApps; }
    virtual void refreshManagedApps() {}
    virtual void bulkRemoveApps(const QList<ManagedApp> &items) { Q_UNUSED(items); }

#ifdef ORIGAMI_DEV_BUILD
    struct AiModel {
        QString id, provider, model, label, detail;
    };
    struct AiContext {
        QString summary, theme, branch, repoPath;
        int displays = 0, windows = 0, apps = 0;
    };
    struct AiTurn {
        QString role, content;
        QStringList images;
    };
    struct AiAction {
        QString kind, label, rawJson;
    };
    struct AiReply {
        QString requestId, provider, model, reply, error, contextSummary;
        bool ok = false;
        qint64 elapsedMs = 0;
        QList<AiAction> actions;
        bool devRebuildReady = false;
        QString devRebuildNote;
    };
    struct GithubStatus {
        bool cliAvailable = false;
        bool loggedIn = false;
        bool repoFound = false;
        bool dirty = false;
        QString account;
        QString branch;
    };
    const QList<AiModel> &aiModels() const { return m_aiModels; }
    const AiContext &aiContext() const { return m_aiContext; }
    const GithubStatus &githubStatus() const { return m_githubStatus; }
    virtual void refreshAiModels() {}
    virtual void refreshAiContext(bool includeDesktop, bool includeCodebase) {
        Q_UNUSED(includeDesktop);
        Q_UNUSED(includeCodebase);
    }
    virtual void sendAiPrompt(const QString &requestId, const QString &provider, const QString &model,
                              const QString &prompt, const QList<AiTurn> &history,
                              bool includeDesktop, bool includeCodebase,
                              const QStringList &images = {}) {
        Q_UNUSED(requestId);
        Q_UNUSED(provider);
        Q_UNUSED(model);
        Q_UNUSED(prompt);
        Q_UNUSED(history);
        Q_UNUSED(includeDesktop);
        Q_UNUSED(includeCodebase);
        Q_UNUSED(images);
    }
    virtual void cancelAiPrompt(const QString &requestId) { Q_UNUSED(requestId); }
    virtual void applyAiActions(const QList<AiAction> &actions,
                                std::function<void(bool ok, const QString &summary, bool reloadSettings)> done) {
        Q_UNUSED(actions);
        if (done)
            done(false, QStringLiteral("AI actions unavailable"), false);
    }
    virtual void applyDevUpdate(qint64 appPid, const QString &page,
                                std::function<void(bool ok, const QString &error)> done) {
        Q_UNUSED(appPid);
        Q_UNUSED(page);
        if (done)
            done(false, QStringLiteral("Dev auto-update unavailable"));
    }
    virtual void refreshGithubStatus() {}
    virtual void startGithubLogin() {}
    virtual void logoutGithub() {}
    virtual void pushOrigamiMain(const QString &commitHint) { Q_UNUSED(commitHint); }
#endif

    virtual void focusWindow(const QString &id) = 0;
    virtual void focusWorkspace(const QString &id) = 0;
    virtual void moveWindow(const QString &window, const QString &workspace) = 0;
    // Starts origamid when it isn't running; false when it can't be found.
    virtual bool start() { return false; }
    // Asks Omarchy, through origamid, to put a theme on.
    virtual void setTheme(const QString &id) = 0;
    virtual void refreshThemes() {}
    // Installs a module Origami ships and turns it on, or removes one.
    virtual void setModule(const QString &id, bool on) = 0;
    // Asks origamid to bring modules in line with the saved settings.
    virtual void syncModules() {}

signals:
    void stateChanged();
    void statusChanged();
    void themesChanged();
    void displaysChanged();
    void shellsChanged();
    void colorsChanged();
    // A mode change finished.
    void colorsDone(bool ok, const QString &error);
    void wallpapersFound(const OrigamiClient::WallpaperPage &page, bool more);
    void wallpaperProblem(const QString &error);
    void savedWallpapersChanged();
    void movingFound(const QString &provider, const QList<OrigamiClient::MovingClip> &clips, bool more);
    void movingProblem(const QString &provider, const QString &error);
    void pexelsKeyChanged();
    void choiceFound(const QString &kind, const OrigamiClient::Choice &choice);
    void choiceDone(const QString &kind, bool ok, const QString &error);
    void profilesChanged();
    void loginChanged();
    void loginDone(bool on, bool ok, const QString &error);
    void shortcutsChanged();
    void shortcutsDone(bool ok, const QString &error);
    void profileDone(const QString &what, const QString &name, bool ok, const QString &error);
    void collectionsChanged();
    void wallhavenAccountChanged();
    void wallpaperSaved();
    void wallpaperSet(const QString &id, bool ok, const QString &error);
    void themeMade(const QString &id, bool ok, const QString &error);
    void customThemeSaved(const QString &id, bool ok, const QString &error);
    void themeForked(const QString &id, bool ok, const QString &error);
    void paletteExtracted(const QMap<QString, QString> &colors, bool ok, const QString &error);
    void sourcesChanged();
    void sourceActionDone(bool ok, const QString &error);
    void sourceTested(const OrigamiClient::SourceHealth &health);
    void discoverFound(const OrigamiClient::DiscoverPage &page, bool more);
    void discoverProblem(const QString &error);
    void liquidChanged();
    void omagamiPendingChanged();
    void omagamiMigrated(bool ok, const QStringList &report, const QString &error);
    void liquidRebuilt(bool ok, const QString &error);
    void catalogFound(const OrigamiClient::CatalogPage &page, bool more);
    void catalogProblem(const QString &error);
    void catalogThemeDone(const QString &slug, bool installed, bool ok, const QString &error);
    // A shell action finished: what it did, or why it couldn't.
    void shellDone(const QString &id, bool ok, const QString &error, const QStringList &report);
    // The terminal installing or removing packages closed.
    void packagesDone(bool ok);
    // A display change went through, or didn't.
    void displaysApplied(bool ok, const QString &error);
    void bootTimeChanged();
    void modulesChanged();
    // A module was added or removed (ok), or couldn't be.
    void moduleDone(const QString &id, bool on, bool ok, const QString &error);
    // A theme went on (ok) or didn't; previous is what was on before.
    void themeApplied(const QString &id, const QString &previous, bool ok, const QString &error);
    void wallpaperEngineStatusChanged();
    void matugenRemovableChanged();
    void matugenRemoved(bool ok, const QString &error);
    void managedAppsChanged();
    void appsRemoved(bool ok, const QString &summary);
#ifdef ORIGAMI_DEV_BUILD
    void aiModelsChanged();
    void aiContextChanged();
    void aiPromptProgress(const QString &requestId, const QString &line);
    void aiPromptFinished(const OrigamiClient::AiReply &reply);
    void githubStatusChanged();
    void githubAuthCode(const QString &code, const QString &url);
    void githubAuthFinished(bool ok, const QString &account, const QString &error);
    void githubPushProgress(const QString &line);
    void githubPushFinished(bool ok, const QString &commit, const QString &summary, const QString &error);
#endif

protected:
    void setState(const State &state);
    void setStatus(Status status, const QString &problem = {});
    void setThemes(const Themes &themes);
    void setDisplays(const QList<Display> &displays);
    void setShells(const QList<Shell> &shells);
    void setColorsState(const QString &mode, bool matugen, const QMap<QString, QString> &palette);
    void setColorsBusy(bool busy);
    void setSavedWallpapers(const QList<SavedWallpaper> &saved);
    void setCollections(const QList<WallhavenCollection> &c);
    void setWallhavenAccountState(const QString &user, bool key);
    void setSettingWallpaper(const QString &id);
    void setBusyShell(const QString &id);
    void setUptime(qint64 seconds);
    void setModules(const QList<Module> &modules);

    State m_state;
    Themes m_themes;
    QList<Display> m_displays;
    QList<Shell> m_shells;
    QString m_colorsMode = QStringLiteral("off");
    bool m_matugen = false, m_colorsBusy = false;
    QMap<QString, QString> m_colorsPalette;
    QList<SavedWallpaper> m_saved;
    QList<WallhavenCollection> m_collections;
    QString m_wallhavenUser, m_settingWallpaper;
    bool m_wallhavenKey = false;
    bool m_makingTheme = false;
    LiquidStatus m_liquid;
    bool m_omagamiPending = false;
    bool m_hasPexelsKey = false;
    QStringList m_profiles;
    LoginStatus m_login;
    QList<ShortcutEntry> m_shortcuts;
    QList<WallpaperSourceInfo> m_sources;
    WallpaperEngineStatus m_weStatus;
    bool m_matugenRemovable = false;
    QList<ManagedApp> m_managedApps;
    void setManagedApps(const QList<ManagedApp> &list) {
        m_managedApps = list;
        emit managedAppsChanged();
    }
#ifdef ORIGAMI_DEV_BUILD
    QList<AiModel> m_aiModels;
    AiContext m_aiContext;
    GithubStatus m_githubStatus;
    void setAiModels(const QList<AiModel> &list) {
        m_aiModels = list;
        emit aiModelsChanged();
    }
    void setAiContext(const AiContext &ctx) {
        m_aiContext = ctx;
        emit aiContextChanged();
    }
    void setGithubStatus(const GithubStatus &st) {
        m_githubStatus = st;
        emit githubStatusChanged();
    }
#endif
    void setWallpaperEngineStatus(const WallpaperEngineStatus &s) {
        m_weStatus = s;
        emit wallpaperEngineStatusChanged();
    }
    void setMatugenRemovable(bool removable) {
        if (m_matugenRemovable == removable)
            return;
        m_matugenRemovable = removable;
        emit matugenRemovableChanged();
    }
    void setWallpaperSources(const QList<WallpaperSourceInfo> &list) {
        m_sources = list;
        emit sourcesChanged();
    }
    void setLoginStatus(const LoginStatus &l) {
        m_login = l;
        emit loginChanged();
    }
    void setShortcuts(const QList<ShortcutEntry> &list) {
        m_shortcuts = list;
        emit shortcutsChanged();
    }
    void setProfiles(const QStringList &p) {
        if (p == m_profiles)
            return;
        m_profiles = p;
        emit profilesChanged();
    }
    void setHasPexelsKey(bool has) {
        if (has == m_hasPexelsKey)
            return;
        m_hasPexelsKey = has;
        emit pexelsKeyChanged();
    }
    void setOmagamiPending(bool pending) {
        if (pending == m_omagamiPending)
            return;
        m_omagamiPending = pending;
        emit omagamiPendingChanged();
    }
    void setLiquid(const LiquidStatus &s) {
        m_liquid = s;
        emit liquidChanged();
    }
    QString m_busyShell;
    QString m_applying, m_applyingFrom;
    QDateTime m_boot;
    QList<Module> m_modules;
    QString m_busyModule;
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
    void setTheme(const QString &id) override;
    void refreshThemes() override;
    void setDisplay(const QString &name, const QString &what, const QString &value) override;
    void arrangeDisplays(const QString &layout) override;
    void refreshDisplays() override;
    void refreshShells() override;
    void refreshColors() override;
    void setColorsMode(const QString &mode, const QStringList &got) override;
    void colorsLeftovers(std::function<void(QStringList)> done) override;
    void searchWallpapers(const QString &query, const QString &sort, int page, const QString &seed) override;
    void openCollection(qint64 id, int page) override;
    void refreshCollections() override;
    void setWallpaper(const QString &id) override;
    void saveWallpaper(const QString &id) override;
    void searchMoving(const QString &provider, const QString &query, int page) override;
    void setMoving(const QString &provider, const QString &id) override;
    void setPexelsKey(const QString &key) override;
    void refreshChoice(const QString &kind) override;
    void setChoice(const QString &kind, const QString &name) override;
    void refreshProfiles() override;
    void refreshLogin() override;
    void setLogin(bool on) override;
    void refreshShortcuts() override;
    void applyShortcuts(const QMap<QString, QString> &changes) override;
    void resetShortcuts() override;
    void setShortcutCapture(bool on) override;
    void saveProfile(const QString &name) override;
    void loadProfile(const QString &name) override;
    void forgetProfile(const QString &name) override;
    void useSavedWallpaper(const QString &file) override;
    void forgetWallpaper(const QString &id) override;
    void refreshSavedWallpapers() override;
    void migrateOmagami() override;
    void refreshLiquid() override;
    void rebuildLiquid() override;
    void searchCatalog(const QString &query, const QString &hue, int page, bool refresh) override;
    void searchPalettes(const QString &source, const QString &query, const QString &hue, int page) override;
    void installCatalogTheme(const QString &slug, bool accepted) override;
    void removeCatalogTheme(const QString &slug) override;
    void makeTheme(const QString &source, bool putOn) override;
    void readThemeDraft(const QString &id, std::function<void(const ThemeDraft &, const QString &error)> done) override;
    void saveCustomTheme(const ThemeDraft &draft, bool apply) override;
    void makeThemeFromFiles(const QString &name, const QStringList &files, bool light, bool putOn) override;
    void forkTheme(const QString &sourceId, const QString &newName) override;
    void deleteUserTheme(const QString &id, std::function<void(bool ok, const QString &error)> done) override;
    void extractPalette(const QString &image, bool light, const QString &scheme, int sourceIndex) override;
    void convertBase16(const QString &file, std::function<void(const QString &id, const QString &error)> done) override;
    void refreshWallpaperEngineStatus() override;
    void refreshMatugenRemovable() override;
    void removeMatugen() override;
    void refreshSources() override;
    void setSourceEnabled(const QString &id, bool enabled) override;
    void setSourceConfig(const QString &id, const QVariantMap &payload) override;
    void clearSourceCredentials(const QString &id) override;
    void addCustomSource(const QString &name, const QString &kind, const QString &location) override;
    void removeCustomSource(const QString &id) override;
    void testSource(const QString &id) override;
    void discoverSearch(const DiscoverQuery &q, bool more = false) override;
    void discoverSave(const QString &source, const QString &id, const QString &downloadUrl) override;
    void discoverApply(const QString &source, const QString &id, const QString &downloadUrl) override;
    void setWallhavenAccount(const QString &username, const QString &key) override;
    void installShell(const QString &id, const QStringList &got) override;
    void removeShell(const QString &id) override;
    void runShell(const QString &id, bool on) override;
    void setShellAtLogin(const QString &id, bool on) override;
    void shellLeftovers(const QString &id, std::function<void(QStringList)> done) override;
    void changePackages(const QStringList &packages, bool install) override;
    void setModule(const QString &id, bool on) override;
    void syncModules() override;
    void refreshManagedApps() override;
    void bulkRemoveApps(const QList<ManagedApp> &items) override;
#ifdef ORIGAMI_DEV_BUILD
    void refreshAiModels() override;
    void refreshAiContext(bool includeDesktop, bool includeCodebase) override;
    void sendAiPrompt(const QString &requestId, const QString &provider, const QString &model,
                      const QString &prompt, const QList<AiTurn> &history,
                      bool includeDesktop, bool includeCodebase,
                      const QStringList &images = {}) override;
    void cancelAiPrompt(const QString &requestId) override;
    void applyAiActions(const QList<AiAction> &actions,
                        std::function<void(bool ok, const QString &summary, bool reloadSettings)> done) override;
    void applyDevUpdate(qint64 appPid, const QString &page,
                        std::function<void(bool ok, const QString &error)> done) override;
    void refreshGithubStatus() override;
    void startGithubLogin() override;
    void logoutGithub() override;
    void pushOrigamiMain(const QString &commitHint) override;
#endif

private slots:
    void onChanged(const QStringList &topics);
    void onThemeApplied(const QString &id, bool ok, const QString &error);
    void onDisplaysApplied(bool ok, const QString &error);
    void onShellChanged(const QString &id, bool ok, const QString &error, const QStringList &report);
    void onLiquidChanged(bool ok, const QString &error);
    void onColorsChanged(bool ok, const QString &error);
    void onWallpapersDone(uint token, bool ok, const QString &error, const QString &json);
    void onAppsRemoved(bool ok, const QString &summary, const QString &detailJson);
#ifdef ORIGAMI_DEV_BUILD
    void onAiPromptProgress(const QString &requestId, const QString &line);
    void onAiPromptFinished(const QString &requestId, bool ok, const QString &replyJson);
    void onGithubAuthCode(const QString &code, const QString &url);
    void onGithubAuthFinished(bool ok, const QString &account, const QString &error);
    void onGithubPushProgress(const QString &line);
    void onGithubPushFinished(bool ok, const QString &commit, const QString &summary, const QString &error);
#endif
    void refreshModulesSlot();

private:
    void refresh();
    void connected();
    void refreshModules();
    void call(const QString &method, const QVariantList &args);
    // A Wallpapers1 call answered later by Done(token, …).
    void wallpaperCall(const QString &method, const QVariantList &args, const QString &kind);
    void refreshWallhavenAccount();

    QDBusServiceWatcher m_watcher;
    bool m_syncInFlight = false;
    bool m_syncPending = false;
    quint64 m_stateGen = 0;
    // What each token is for: "page", "more", "collections" or "set:<id>".
    QMap<uint, QString> m_wallpaperTokens;
    // Answers that came before their token did.
    struct Early {
        bool ok;
        QString error, json;
    };
    QMap<uint, Early> m_early;
};

// Made-up monitors and windows: for screenshots and tests, never anyone's own.
class DemoOrigamiClient : public OrigamiClient {
    Q_OBJECT

public:
    explicit DemoOrigamiClient(QObject *parent = nullptr);
    bool isDemo() const override { return true; }
    void focusWindow(const QString &id) override;
    void focusWorkspace(const QString &id) override;
    void moveWindow(const QString &window, const QString &workspace) override;
    void setTheme(const QString &id) override;
    void setModule(const QString &id, bool on) override;
    void syncModules() override { calls << "syncModules"; }
    void setDisplay(const QString &name, const QString &what, const QString &value) override;
    void arrangeDisplays(const QString &layout) override;
    void installShell(const QString &id, const QStringList &got) override;
    void removeShell(const QString &id) override;
    void runShell(const QString &id, bool on) override;
    void setShellAtLogin(const QString &id, bool on) override;
    void shellLeftovers(const QString &id, std::function<void(QStringList)> done) override;
    void changePackages(const QStringList &packages, bool install) override;
    void setColorsMode(const QString &mode, const QStringList &got) override;
    void colorsLeftovers(std::function<void(QStringList)> done) override;
    // Whether the demo has Matugen, for tests.
    void setDemoMatugen(bool have) { setColorsState(colorsMode(), have, colorsPalette()); }

private:
    bool m_demoGotMatugen = false;

public:
    void searchWallpapers(const QString &query, const QString &sort, int page, const QString &seed) override;
    void openCollection(qint64 id, int page) override;
    void refreshCollections() override;
    void setWallpaper(const QString &id) override;
    void saveWallpaper(const QString &id) override;
    void searchMoving(const QString &provider, const QString &query, int page) override;
    void setMoving(const QString &provider, const QString &id) override;
    void setPexelsKey(const QString &key) override;
    void refreshChoice(const QString &kind) override;
    void setChoice(const QString &kind, const QString &name) override;
    void refreshProfiles() override;
    void refreshLogin() override;
    void setLogin(bool on) override;
    void refreshShortcuts() override;
    void applyShortcuts(const QMap<QString, QString> &changes) override;
    void resetShortcuts() override;
    void setShortcutCapture(bool on) override;
    void saveProfile(const QString &name) override;
    void loadProfile(const QString &name) override;
    void forgetProfile(const QString &name) override;
    void useSavedWallpaper(const QString &file) override;
    void forgetWallpaper(const QString &id) override;
    void setWallhavenAccount(const QString &username, const QString &key) override;
    void makeTheme(const QString &source, bool putOn) override;
    void searchCatalog(const QString &query, const QString &hue, int page, bool refresh) override;
    void searchPalettes(const QString &source, const QString &query, const QString &hue, int page) override;
    void installCatalogTheme(const QString &slug, bool accepted) override;
    void removeCatalogTheme(const QString &slug) override;
    QList<CatalogTheme> demoCatalog;
    void rebuildLiquid() override;
    void migrateOmagami() override;
    void refreshManagedApps() override;
    void bulkRemoveApps(const QList<ManagedApp> &items) override;
#ifdef ORIGAMI_DEV_BUILD
    void refreshAiModels() override;
    void refreshAiContext(bool includeDesktop, bool includeCodebase) override;
    void sendAiPrompt(const QString &requestId, const QString &provider, const QString &model,
                      const QString &prompt, const QList<AiTurn> &history,
                      bool includeDesktop, bool includeCodebase,
                      const QStringList &images = {}) override;
    void cancelAiPrompt(const QString &requestId) override;
    void applyAiActions(const QList<AiAction> &actions,
                        std::function<void(bool ok, const QString &summary, bool reloadSettings)> done) override;
    void applyDevUpdate(qint64 appPid, const QString &page,
                        std::function<void(bool ok, const QString &error)> done) override;
    void refreshGithubStatus() override;
    void startGithubLogin() override;
    void logoutGithub() override;
    void pushOrigamiMain(const QString &commitHint) override;
    bool aiAutoComplete = true;
    bool aiDemoRebuildReady = false;
    bool demoGithubLoggedIn = false;
    QString demoGithubAccount = QStringLiteral("ShaddickDev");
    QString lastAiRequestId;
    QStringList lastAiImages;
#endif
    void setDemoOmagami(bool pending) { setOmagamiPending(pending); }
    QString demoFont = QStringLiteral("JetBrainsMono Nerd Font"), demoIcons = QStringLiteral("Papercraft");
    void setDemoLogin(bool offered, bool encrypted) {
        LoginStatus l;
        l.offered = offered;
        l.encrypted = encrypted;
        setLoginStatus(l);
    }
    // Liquid's state in the demo: ready, missing, stale, restart or unknown.
    void setDemoLiquid(const QString &state, bool canRebuild = true);
    // Whether the demo's rebuild finishes at once (tests) or stays busy.
    bool liquidRebuildsAtOnce = true;
    // When false, setTheme fails the way Omarchy might.
    bool themesWork = true;
    QStringList calls;
};
