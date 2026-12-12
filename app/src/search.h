#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QIcon>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <functional>

class OrigamiClient;
class Settings;

// One thing Spotlight can find, and what choosing it does.
struct Hit {
    enum Kind { App, Page, Window, Theme, Command, File, Calc };
    Kind kind = App;
    // Unique within its kind: a desktop id, page id, window id, path…
    QString id;
    QString title, subtitle;
    // An icon theme name or a file, for apps.
    QString icon;
    // For commands: the program and its arguments; for apps: Exec's.
    QStringList command;
    bool terminal = false;
    double score = 0;
    QString key() const { return QString::number(kind) + ':' + id; }
};

// Something to do with a hit: the first a hit has is what Enter does, the
// second what Ctrl + Enter does; all are in Spotlight's actions (Ctrl + K).
struct HitAction {
    QString id, label;
};

// What's installed and worth finding: desktop apps and Omarchy's commands.
// Read once, again when an applications folder changes, never polled.
class Catalog : public QObject {
    Q_OBJECT

public:
    // Tests pass their own folders.
    explicit Catalog(const QStringList &appDirs = {}, const QString &commandDir = {}, QObject *parent = nullptr);
    const QList<Hit> &apps() const { return m_apps; }
    const QList<Hit> &commands() const { return m_commands; }

    // A .desktop file's entry, or an empty id when it shouldn't be shown.
    static Hit readDesktop(const QString &path, const QString &id);
    // An Omarchy command's header (# omarchy:summary= …), or an empty id when
    // it's hidden or needs arguments.
    static Hit readCommand(const QString &path);

signals:
    void changed();

private:
    void reload();

    QStringList m_appDirs;
    QString m_commandDir;
    QList<Hit> m_apps, m_commands;
    QFileSystemWatcher m_watcher;
    QTimer m_again;
};

// Spotlight's search: apps, Origami's pages, open windows, themes and sums
// with no prefix; each kind on its own behind its prefix (> commands,
// @ files, = sums, # themes, ! windows, all changeable). Results come back
// best first, and things chosen often rise.
class Search : public QObject {
    Q_OBJECT

public:
    struct Prefix {
        QString key, symbol, label;
        Hit::Kind kind;
    };

    Search(Catalog *catalog, OrigamiClient *client, Settings *settings, const QString &historyPath = {},
           QObject *parent = nullptr);

    QList<Prefix> prefixes() const;
    // What a query searches: a prefix's kind, or -1 for everything.
    int kindOf(const QString &query) const;
    QList<Hit> find(const QString &query, int limit = 40);
    // Remembers a choice, so it ranks higher next time.
    void chosen(const Hit &hit);
    // Whether it's among the suggestions, and taking it out of them.
    bool remembered(const Hit &hit) const { return m_history.value(hit.key()) > 0; }
    void forget(const Hit &hit);
    // What can be done with a hit, what Enter does first.
    QList<HitAction> actions(const Hit &hit) const;
    // What Enter does, in a word or two ("Open app").
    static QString primaryLabel(const Hit &hit);

    // How well text matches what was typed: 0 for not at all, higher for
    // a whole match, a start, a word start, a run, or letters in order.
    static double match(const QString &typed, const QString &text);
    // Evaluates a sum (+ − × ÷ ^ % and brackets); false when it isn't one.
    static bool calculate(const QString &text, double *result);

    // Origami's pages, as the app knows them, for finding by name.
    static QList<Hit> pages();

signals:
    // Files arrive a moment after the rest.
    void filesFound();

private:
    QList<Hit> files(const QString &typed);
    void saveHistory();

    Catalog *m_catalog;
    OrigamiClient *m_client;
    Settings *m_settings;
    QString m_historyPath;
    QHash<QString, int> m_history;
    QString m_fileQuery;
    QList<Hit> m_files;
    int m_fileRun = 0;
};

// Does what a hit says. Kept apart so tests can watch instead of launching.
class Runner {
public:
    virtual ~Runner() = default;
    virtual void run(const Hit &hit, OrigamiClient *client);
    // One of the hit's other actions (see Search::actions); "open" is run().
    virtual void act(const Hit &hit, const QString &action, OrigamiClient *client);
};
