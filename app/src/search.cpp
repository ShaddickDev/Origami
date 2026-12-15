#include "search.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QPointer>
#include <QRegularExpression>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUrl>
#include <QtMath>
#include <algorithm>

#include "origamiclient.h"
#include "settings.h"

// ---------------------------------------------------------------- Catalog

Catalog::Catalog(const QStringList &appDirs, const QString &commandDir, QObject *parent)
    : QObject(parent),
      m_appDirs(!appDirs.isEmpty() ? appDirs
                : qEnvironmentVariableIsSet("ORIGAMI_APPLICATIONS")
                    // Screenshots use made-up apps instead of what's installed.
                    ? qEnvironmentVariable("ORIGAMI_APPLICATIONS").split(':', Qt::SkipEmptyParts)
                    : QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation)),
      m_commandDir(commandDir) {
    if (m_commandDir.isEmpty()) {
        const QString omarchy = qEnvironmentVariable("OMARCHY_PATH", QStringLiteral("/usr/share/omarchy"));
        m_commandDir = omarchy + "/bin";
    }
    // An app installed or removed shows up a moment later.
    m_again.setSingleShot(true);
    m_again.setInterval(400);
    connect(&m_again, &QTimer::timeout, this, &Catalog::reload);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_again, qOverload<>(&QTimer::start));
    reload();
}

void Catalog::reload() {
    m_apps.clear();
    QSet<QString> seen;
    for (const QString &dir : m_appDirs) {
        if (QFileInfo(dir).isDir() && !m_watcher.directories().contains(dir))
            m_watcher.addPath(dir);
        QDirIterator it(dir, {"*.desktop"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            // The desktop id: the path under the folder, with / as -.
            const QString id = QDir(dir).relativeFilePath(path).replace('/', '-');
            // The first folder wins: ~/.local/share/applications overrides the system.
            if (seen.contains(id))
                continue;
            seen.insert(id);
            const Hit hit = readDesktop(path, id);
            if (!hit.id.isEmpty())
                m_apps.append(hit);
        }
    }
    m_commands.clear();
    QDirIterator cmds(m_commandDir, {"omarchy-*"}, QDir::Files);
    while (cmds.hasNext()) {
        const Hit hit = readCommand(cmds.next());
        if (!hit.id.isEmpty())
            m_commands.append(hit);
    }
    emit changed();
}

Hit Catalog::readDesktop(const QString &path, const QString &id) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QString lang = QLocale().name().section('_', 0, 0);
    QHash<QString, QString> e;
    bool inEntry = false;
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.startsWith('[')) {
            inEntry = line == "[Desktop Entry]";
            continue;
        }
        if (!inEntry || line.startsWith('#'))
            continue;
        const int eq = line.indexOf('=');
        if (eq > 0)
            e.insert(line.left(eq).trimmed(), line.mid(eq + 1).trimmed());
    }
    const auto local = [&](const QString &key) { return e.value(key + '[' + lang + ']', e.value(key)); };
    if (e.value("Type") != "Application" || e.value("NoDisplay") == "true" || e.value("Hidden") == "true"
        || local("Name").isEmpty() || e.value("Exec").isEmpty())
        return {};
    // Apps meant only for another desktop stay out.
    const QStringList desktops = qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(':', Qt::SkipEmptyParts);
    const QStringList only = e.value("OnlyShowIn").split(';', Qt::SkipEmptyParts);
    const QStringList notIn = e.value("NotShowIn").split(';', Qt::SkipEmptyParts);
    if (!only.isEmpty() && std::none_of(only.begin(), only.end(), [&](const QString &d) { return desktops.contains(d); }))
        return {};
    if (std::any_of(notIn.begin(), notIn.end(), [&](const QString &d) { return desktops.contains(d); }))
        return {};
    Hit h;
    h.kind = Hit::App;
    h.id = id;
    h.title = local("Name");
    QStringList about = {local("GenericName"), local("Comment"), local("Keywords").replace(';', ' ')};
    about.removeAll(QString());
    h.subtitle = about.join(QStringLiteral(" · "));
    h.icon = e.value("Icon");
    // Exec, without the %f-style codes a launcher fills in.
    QStringList exec = QProcess::splitCommand(e.value("Exec"));
    exec.removeIf([](const QString &a) { return a.size() == 2 && a[0] == '%'; });
    h.command = exec;
    h.terminal = e.value("Terminal") == "true";
    return h;
}

Hit Catalog::readCommand(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QHash<QString, QString> meta;
    for (const QByteArray &raw : file.read(4096).split('\n')) {
        const QString line = QString::fromUtf8(raw);
        if (!line.startsWith("# omarchy:"))
            continue;
        const int eq = line.indexOf('=');
        if (eq > 0)
            meta.insert(line.mid(10, eq - 10), line.mid(eq + 1).trimmed());
    }
    // Hidden commands are Omarchy's own plumbing; one that needs arguments
    // can't run from a search.
    if (meta.value("summary").isEmpty() || meta.value("hidden") == "true" || meta.value("args").contains('<'))
        return {};
    Hit h;
    h.kind = Hit::Command;
    h.id = QFileInfo(path).fileName();
    h.title = meta.value("summary");
    h.subtitle = h.id.section('-', 0, 0) + ' ' + h.id.section('-', 1).replace('-', ' ');
    h.command = {path};
    h.icon = QStringLiteral("utilities-terminal");
    // A command that asks for a password needs a terminal to ask in.
    h.terminal = meta.value("requires-sudo") == "true";
    return h;
}

// ----------------------------------------------------------------- Search

Search::Search(Catalog *catalog, OrigamiClient *client, Settings *settings, const QString &historyPath, QObject *parent)
    : QObject(parent), m_catalog(catalog), m_client(client), m_settings(settings), m_historyPath(historyPath) {
    if (m_historyPath.isEmpty())
        m_historyPath = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + "/origami/spotlight.json";
    QFile file(m_historyPath);
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
        for (auto it = o.begin(); it != o.end(); ++it)
            m_history.insert(it.key(), it.value().toInt());
    }
}

QList<Search::Prefix> Search::prefixes() const {
    const auto sym = [this](const QString &key) { return m_settings->text(key); };
    return {{"spotlight.prefix.commands", sym("spotlight.prefix.commands"), tr("Omarchy commands"), Hit::Command},
            {"spotlight.prefix.files", sym("spotlight.prefix.files"), tr("Files"), Hit::File},
            {"spotlight.prefix.calc", sym("spotlight.prefix.calc"), tr("Sums"), Hit::Calc},
            {"spotlight.prefix.themes", sym("spotlight.prefix.themes"), tr("Themes"), Hit::Theme},
            {"spotlight.prefix.frames", sym("spotlight.prefix.frames"), tr("Frames"), Hit::Window}};
}

int Search::kindOf(const QString &query) const {
    for (const Prefix &p : prefixes())
        if (!p.symbol.isEmpty() && query.startsWith(p.symbol))
            return p.kind;
    return -1;
}

double Search::match(const QString &typedRaw, const QString &textRaw) {
    const QString typed = typedRaw.trimmed().toCaseFolded();
    const QString text = textRaw.toCaseFolded();
    if (typed.isEmpty())
        return 1;
    // Several words: each has to match somewhere, and the weakest counts.
    const QStringList words = typed.split(' ', Qt::SkipEmptyParts);
    if (words.size() > 1) {
        double worst = 1e9;
        for (const QString &w : words)
            worst = qMin(worst, match(w, text));
        return worst;
    }
    if (text == typed)
        return 100;
    if (text.startsWith(typed))
        return 85 - qMin(10.0, (text.size() - typed.size()) * 0.2);
    for (int i = text.indexOf(typed); i > 0; i = text.indexOf(typed, i + 1)) {
        const QChar before = text[i - 1];
        if (!before.isLetterOrNumber())
            return 68;
    }
    if (text.contains(typed))
        return 50;
    // Letters in order, from a word start and not spread too thin: "ffx"
    // finds Firefox, "vsc" Visual Studio Code.
    for (int start = 0; start < text.size(); ++start) {
        if (text[start] != typed[0] || (start > 0 && text[start - 1].isLetterOrNumber()))
            continue;
        int at = start + 1, run = 0;
        double score = 3;
        bool whole = true;
        for (int k = 1; k < typed.size(); ++k) {
            int found = text.indexOf(typed[k], at);
            // The next letter close by, or else at the start of a later word.
            if (found > at + 3) {
                found = -1;
                for (int j = at; j < text.size(); ++j)
                    if (text[j] == typed[k] && (j <= at + 3 || !text[j - 1].isLetterOrNumber())) {
                        found = j;
                        break;
                    }
            }
            if (found < 0) {
                whole = false;
                break;
            }
            run = found == at ? run + 1 : 0;
            const bool wordStart = !text[found - 1].isLetterOrNumber();
            score += 1 + run + (wordStart ? 2 : 0);
            at = found + 1;
        }
        if (whole)
            return qMin(40.0, 12 + score * 1.4);
    }
    return 0;
}

namespace {
// A small recursive-descent reader for sums.
struct Sum {
    QString s;
    int i = 0;
    bool ok = true;
    void space() {
        while (i < s.size() && s[i].isSpace())
            ++i;
    }
    bool eat(QChar c) {
        space();
        if (i < s.size() && s[i] == c) {
            ++i;
            return true;
        }
        return false;
    }
    double number() {
        space();
        if (eat('(')) {
            const double v = expr();
            if (!eat(')'))
                ok = false;
            return v;
        }
        if (eat('-'))
            return -power();
        if (eat('+'))
            return power();
        const int start = i;
        while (i < s.size() && (s[i].isDigit() || s[i] == '.'))
            ++i;
        bool good = false;
        const double v = s.mid(start, i - start).toDouble(&good);
        if (!good)
            ok = false;
        // 50% is a half.
        if (eat('%'))
            return v / 100;
        return v;
    }
    double power() {
        const double base = number();
        if (eat('^'))
            return qPow(base, power());
        return base;
    }
    double term() {
        double v = power();
        for (;;) {
            if (eat('*') || eat(QChar(0x00D7)) || eat('x'))
                v *= power();
            else if (eat('/') || eat(QChar(0x00F7))) {
                const double d = power();
                if (d == 0)
                    ok = false;
                v = d == 0 ? 0 : v / d;
            } else
                return v;
        }
    }
    double expr() {
        double v = term();
        for (;;) {
            if (eat('+'))
                v += term();
            else if (eat('-') || eat(QChar(0x2212)))
                v -= term();
            else
                return v;
        }
    }
};
} // namespace

bool Search::calculate(const QString &text, double *result) {
    Sum sum{text.trimmed(), 0, true};
    // A lone number isn't a sum worth answering.
    if (sum.s.isEmpty() || !sum.s.contains(QRegularExpression("[-+*/^%()×÷−x]")))
        return false;
    const QChar first = sum.s[0];
    if (!first.isDigit() && first != '(' && first != '-' && first != '.')
        return false;
    const double v = sum.expr();
    sum.space();
    if (!sum.ok || sum.i != sum.s.size() || !qIsFinite(v))
        return false;
    *result = v;
    return true;
}

QList<Hit> Search::pages() {
    struct P {
        const char *id;
        QString title, about;
    };
    const QList<P> list = {
        {"home", tr("Home"), tr("Your desktop at a glance")},
        {"appearance", tr("Themes"), tr("Appearance · Installed, Discover, Create and Schedule")},
        {"themes", tr("Installed themes"), tr("Themes · Switch between installed desktop themes")},
        {"browse", tr("Discover themes"), tr("Themes · Install community themes and palettes")},
        {"studio", tr("Theme Studio"), tr("Themes · Create or edit a custom theme")},
        {"schedule", tr("Theme schedule"), tr("Themes · Day and night schedule and flyout picker")},
        {"wallpapers", tr("Wallpapers"), tr("Appearance · Manage desktop backgrounds")},
        {"library", tr("Wallpaper library"), tr("Wallpapers · Import, preview and favourite pictures")},
        {"pictures", tr("Discover wallpapers"), tr("Wallpapers · Wallhaven, collections and more sources")},
        {"motion", tr("Slideshow & Motion"), tr("Wallpapers · Slideshow and moving wallpapers")},
        {"palette", tr("Wallpaper palette"), tr("Wallpapers · Create a palette from your background")},
        {"sources", tr("Wallpaper sources"), tr("Wallpapers · Configure sources and API keys")},
        {"glass", tr("Glass"), tr("Appearance · Frost, clarity and liquid glass")},
        {"blur", tr("Blur"), tr("Glass · Background blur")},
        {"exceptions", tr("App Exceptions"), tr("Glass · Keep games and videos solid")},
        {"colours", tr("Colours & Fonts"), tr("Appearance · App colours, monospace font and icons")},
        {"lock", tr("Lock & Login"), tr("Appearance · Lock screen and login screen")},
        {"frames", tr("Windows"), tr("Desktop · Frames, corners, borders and layout")},
        {"gaps", tr("Gaps"), tr("Windows · Space between windows and screen edges")},
        {"snapping", tr("Snapping"), tr("Windows · Snap layouts and frame organiser")},
        {"displays", tr("Displays"), tr("Desktop · Monitor resolution, refresh, scale and arrangement")},
        {"bar", tr("Bar & Island"), tr("Desktop · Style, position and size")},
        {"widgets", tr("Widgets"), tr("Bar & Island · Clock, live activities and window title")},
        {"behaviour", tr("Behaviour"), tr("Bar & Island · Autohide, hover and click")},
        {"shells", tr("Shells"), tr("Desktop · Custom shells from GitHub")},
        {"spotlight", tr("Spotlight"), tr("Desktop · Search key, prefixes and placement")},
        {"shortcuts", tr("Shortcuts"), tr("Desktop · Keyboard shortcuts and remapping")},
        {"apps", tr("Apps"), tr("System · Bulk remove installed apps, Flatpaks and webapps")},
        {"general", tr("Preferences"), tr("System · General and advanced")},
        {"interface", tr("Interface"), tr("Preferences · Motion and paper bursts")},
        {"profiles", tr("Profiles"), tr("Preferences · Save and load whole desktop setups")},
        {"advanced", tr("Advanced"), tr("Preferences · Disable or uninstall Origami")},
    };
    QList<Hit> out;
    for (const P &p : list) {
        Hit h;
        h.kind = Hit::Page;
        h.id = p.id;
        h.title = p.title;
        h.subtitle = p.about;
        h.icon = p.id;
        out.append(h);
    }
    return out;
}

QList<Hit> Search::files(const QString &typed) {
    if (typed.trimmed().size() < 2)
        return {};
    if (typed == m_fileQuery)
        return m_files;
    // Searched off the GUI thread; the newest search wins.
    m_fileQuery = typed;
    m_files.clear();
    const int run = ++m_fileRun;
    QPointer<Search> self(this);
    const QString home = QDir::homePath();
    QThreadPool::globalInstance()->start([self, run, typed, home] {
        QList<Hit> found;
        const QDir homeDir(home);
        // Walk breadth-first without entering hidden folders (config, caches,
        // .ssh, etc.), so they neither leak into results nor burn the cap.
        QStringList queue{home};
        int seen = 0;
        for (int qi = 0; qi < queue.size() && seen < 60000 && found.size() < 60; ++qi) {
            const QDir dir(queue[qi]);
            const QFileInfoList entries =
                dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::NoSymLinks);
            for (const QFileInfo &fi : entries) {
                if (seen >= 60000 || found.size() >= 60)
                    break;
                ++seen;
                const QString name = fi.fileName();
                if (name.startsWith('.'))
                    continue;
                const QString path = fi.absoluteFilePath();
                if (fi.isDir())
                    queue.append(path);
                const double m = match(typed, name);
                if (m >= 50) {
                    Hit h;
                    h.kind = Hit::File;
                    h.id = path;
                    h.title = name;
                    const QString rel = homeDir.relativeFilePath(fi.path());
                    h.subtitle = (rel == QLatin1String(".") || rel.isEmpty()) ? QStringLiteral("~")
                                                                             : QStringLiteral("~/") + rel;
                    h.icon = fi.isDir() ? QStringLiteral("folder") : QString();
                    h.score = m;
                    found.append(h);
                }
            }
        }
        QMetaObject::invokeMethod(qApp, [self, run, found] {
            if (!self || run != self->m_fileRun)
                return;
            self->m_files = found;
            emit self->filesFound();
        });
    });
    return {};
}

QList<Hit> Search::find(const QString &query, int limit) {
    const int kind = kindOf(query);
    const QString typed = kind >= 0 ? query.mid(1).trimmed() : query.trimmed();
    QList<Hit> pool;
    const auto want = [kind](Hit::Kind k) { return kind < 0 || kind == k; };

    if (kind < 0 || kind == Hit::Calc) {
        double v = 0;
        if (calculate(typed, &v)) {
            Hit h;
            h.kind = Hit::Calc;
            h.id = typed;
            h.title = QLocale().toString(v, 'g', 12);
            h.subtitle = tr("%1 · Enter copies it").arg(typed);
            h.score = 1000;
            pool.append(h);
        }
        if (kind == Hit::Calc)
            return pool;
    }
    if (typed.isEmpty() && kind < 0) {
        // Nothing typed: what's chosen most, as long as it's still there.
        QList<Hit> all = m_catalog->apps() + pages();
        for (Hit &h : all)
            h.score = m_history.value(h.key());
        all.removeIf([](const Hit &h) { return h.score <= 0; });
        std::stable_sort(all.begin(), all.end(), [](const Hit &a, const Hit &b) { return a.score > b.score; });
        return all.mid(0, 8);
    }
    if (kind == Hit::File)
        return files(typed).mid(0, limit);

    if (want(Hit::App))
        pool += m_catalog->apps();
    if (kind < 0)
        pool += pages();
    if (want(Hit::Command) && kind == Hit::Command)
        pool += m_catalog->commands();
    if (want(Hit::Window) && m_client)
        for (const auto &w : m_client->state().windows) {
            Hit h;
            h.kind = Hit::Window;
            h.id = w.id;
            h.title = w.title.isEmpty() ? w.appId : w.title;
            h.subtitle = tr("%1 · workspace %2").arg(w.appId, w.workspace);
            h.icon = w.appId;
            pool.append(h);
        }
    if (want(Hit::Theme) && m_client)
        for (const auto &t : m_client->themes().list) {
            Hit h;
            h.kind = Hit::Theme;
            h.id = t.id;
            h.title = t.name;
            h.subtitle = t.current ? tr("Theme · wearing it now") : tr("Theme");
            pool.append(h);
        }

    // How much each kind counts when the match is equal.
    static const double weight[] = {1.0, 0.9, 0.85, 0.8, 0.9, 0.8, 1.0};
    QList<Hit> out;
    for (Hit &h : pool) {
        if (h.score >= 1000) {
            out.append(h);
            continue;
        }
        // The subtitle counts only for whole words in it, never scattered letters.
        const double sub = match(typed, h.subtitle);
        const double m = qMax(match(typed, h.title), sub > 40 ? sub * 0.55 : 0);
        if (m <= 0)
            continue;
        h.score = m * weight[h.kind] + qLn(1 + m_history.value(h.key())) * 6;
        out.append(h);
    }
    std::stable_sort(out.begin(), out.end(), [](const Hit &a, const Hit &b) { return a.score > b.score; });
    return out.mid(0, limit);
}

void Search::chosen(const Hit &hit) {
    if (hit.kind == Hit::Calc || hit.kind == Hit::File)
        return;
    m_history[hit.key()] += 1;
    saveHistory();
}

void Search::forget(const Hit &hit) {
    if (m_history.remove(hit.key()))
        saveHistory();
}

QString Search::primaryLabel(const Hit &hit) {
    switch (hit.kind) {
    case Hit::App:
        return tr("Open app");
    case Hit::Page:
        return tr("Open in Origami");
    case Hit::Window:
        return tr("Focus frame");
    case Hit::Theme:
        return tr("Put on theme");
    case Hit::Command:
        return tr("Run command");
    case Hit::File:
        return tr("Open file");
    case Hit::Calc:
        return tr("Copy answer");
    }
    return QString();
}

QList<HitAction> Search::actions(const Hit &hit) const {
    QList<HitAction> out{{"open", primaryLabel(hit)}};
    switch (hit.kind) {
    case Hit::App:
        out << HitAction{"copy-title", tr("Copy name")};
        break;
    case Hit::Window:
        out << HitAction{"bring-here", tr("Bring to this workspace")} << HitAction{"copy-title", tr("Copy title")};
        break;
    case Hit::Theme:
        out << HitAction{"copy-title", tr("Copy name")};
        break;
    case Hit::Command:
        out << HitAction{"copy-command", tr("Copy command")};
        break;
    case Hit::File:
        out << HitAction{"open-folder", tr("Open the folder it's in")} << HitAction{"copy-path", tr("Copy path")};
        break;
    case Hit::Calc:
        out << HitAction{"copy-sum", tr("Copy the whole sum")};
        break;
    case Hit::Page:
        break;
    }
    if (remembered(hit))
        out << HitAction{"forget", tr("Take out of suggestions")};
    return out;
}

void Search::saveHistory() {
    QJsonObject o;
    for (auto it = m_history.begin(); it != m_history.end(); ++it)
        o.insert(it.key(), it.value());
    QDir().mkpath(QFileInfo(m_historyPath).absolutePath());
    QSaveFile file(m_historyPath);
    file.setDirectWriteFallback(false);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

// ----------------------------------------------------------------- Runner

static bool have(const QString &program) { return !QStandardPaths::findExecutable(program).isEmpty(); }

void Runner::run(const Hit &hit, OrigamiClient *client) {
    switch (hit.kind) {
    case Hit::App:
        // Through uwsm when it's there, so the app gets its own session scope
        // as when Omarchy's launcher starts it.
        if (have("uwsm-app"))
            QProcess::startDetached("uwsm-app", {"--", hit.id});
        else if (hit.terminal && have("xdg-terminal-exec"))
            QProcess::startDetached("xdg-terminal-exec", hit.command);
        else if (!hit.command.isEmpty())
            QProcess::startDetached(hit.command.first(), hit.command.mid(1));
        break;
    case Hit::Command:
        if (hit.terminal && have("xdg-terminal-exec"))
            QProcess::startDetached("xdg-terminal-exec", hit.command);
        else
            QProcess::startDetached(hit.command.first(), hit.command.mid(1));
        break;
    case Hit::Page: {
        // The app opens at that page, or turns to it if it's open already.
        QDBusConnection bus = QDBusConnection::sessionBus();
        const QString app = QStringLiteral("io.github.shaddickdev.Origami.App");
        if (bus.isConnected() && bus.interface()->isServiceRegistered(app)) {
            bus.call(QDBusMessage::createMethodCall(app, "/io/github/shaddickdev/Origami/App",
                                                    "io.github.shaddickdev.Origami.App1", "ShowPage")
                         << hit.id,
                     QDBus::NoBlock);
        } else {
            QString exe = QStandardPaths::findExecutable("origami");
            const QString sibling = QDir(QCoreApplication::applicationDirPath()).filePath("../app/origami");
            if (QFileInfo(QCoreApplication::applicationFilePath()).fileName() == "origami")
                exe = QCoreApplication::applicationFilePath();
            else if (exe.isEmpty() && QFileInfo(sibling).isExecutable())
                exe = sibling;
            if (!exe.isEmpty())
                QProcess::startDetached(exe, {"--page", hit.id});
        }
        break;
    }
    case Hit::Window:
        if (client)
            client->focusWindow(hit.id);
        break;
    case Hit::Theme:
        if (client)
            client->setTheme(hit.id);
        break;
    case Hit::File:
        QDesktopServices::openUrl(QUrl::fromLocalFile(hit.id));
        break;
    case Hit::Calc:
        QGuiApplication::clipboard()->setText(hit.title);
        break;
    }
}

void Runner::act(const Hit &hit, const QString &action, OrigamiClient *client) {
    if (action == "open") {
        run(hit, client);
    } else if (action == "copy-title") {
        QGuiApplication::clipboard()->setText(hit.title);
    } else if (action == "copy-path") {
        QGuiApplication::clipboard()->setText(hit.id);
    } else if (action == "copy-command") {
        QGuiApplication::clipboard()->setText(hit.command.join(' '));
    } else if (action == "copy-sum") {
        QGuiApplication::clipboard()->setText(hit.id + " = " + hit.title);
    } else if (action == "open-folder") {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(hit.id).absolutePath()));
    } else if (action == "bring-here" && client) {
        for (const auto &w : client->state().workspaces)
            if (w.focused) {
                client->moveWindow(hit.id, w.id);
                client->focusWindow(hit.id);
                break;
            }
    }
}
