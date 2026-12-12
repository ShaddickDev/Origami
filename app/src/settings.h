#pragma once

#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QHash>
#include <QList>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariant>

// Origami's settings, in ~/.config/origami/settings.json (removed with
// Origami by `origamid uninstall`). Every key is declared with its default
// and its range or choices, so a bad file or a bad call can't store nonsense.
// Every change can be undone, and the steps of one gesture (a dial turned in
// one go) undo together.
class Settings : public QObject {
    Q_OBJECT

public:
    // A lock screen style's name, as the Lock screen page shows it.
    static QString lockStyleName(const QString &style);
    static QString appSchemeName(const QString &scheme);
    struct Spec {
        QString key;
        QVariant fallback;
        int min = 0, max = 0;   // for numbers
        QStringList choices;    // for choices
    };

    // Tests pass a file of their own.
    explicit Settings(const QString &path = {}, QObject *parent = nullptr);
    ~Settings() override;

    static const QList<Spec> &specs();
    static QString defaultPath();
    QString path() const { return m_path; }

    QVariant value(const QString &key) const;
    int intValue(const QString &key) const { return value(key).toInt(); }
    bool boolValue(const QString &key) const { return value(key).toBool(); }
    QString text(const QString &key) const { return value(key).toString(); }

    // Stores a change, clamped to the key's range; false for an unknown key
    // or a choice that doesn't exist.
    bool set(const QString &key, const QVariant &value);

    bool canUndo() const { return !m_undo.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }
    // The key that changed, or empty when there was nothing to undo.
    QString undo();
    QString redo();

    // One line saying what a key is now, for the undo toast.
    QString describe(const QString &key) const;
    // What went wrong reading or writing the file, if anything.
    QString problem() const { return m_problem; }
    // Writes now instead of after the short pause that batches a drag.
    bool flush();
    // Re-reads settings.json from disk after origamid updates it (profile load, migration).
    void reload();
    // For a reader such as the bar: follow the file as the app saves it,
    // never writing it. Changes arrive as changed(), with no undo steps.
    void follow();

signals:
    void changed(const QString &key);
    void problemChanged();
    // The file was written: origamid can bring modules in line with it.
    void saved();

private:
    struct Step {
        QString key;
        QVariant before, after;
    };
    const Spec *spec(const QString &key) const;
    QVariant normalise(const Spec &spec, const QVariant &value, bool *ok) const;
    void apply(const QString &key, const QVariant &value);
    void load();
    void reread();
    void setProblem(const QString &problem);

    QString m_path;
    QHash<QString, QVariant> m_values;
    QList<Step> m_undo, m_redo;
    QElapsedTimer m_lastStep;
    QTimer m_save;
    QString m_problem;
    QFileSystemWatcher *m_watcher = nullptr;
    QTimer m_reread;
};
