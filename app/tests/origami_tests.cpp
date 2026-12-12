#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QShortcut>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "barplacer.h"
#include "chrome.h"
#include "desktopmap.h"
#include "dial.h"
#include "foldswitch.h"
#include "home.h"
#include "mainwindow.h"
#include "motion.h"
#include "origamiclient.h"
#include "rail.h"
#include "settings.h"
#include "specimen.h"
#include "stage.h"
#include "style.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

void mouse(QWidget *w, QEvent::Type type, QPointF at, Qt::MouseButtons buttons) {
    QMouseEvent event(type, at, w->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons,
                      Qt::NoModifier);
    QCoreApplication::sendEvent(w, &event);
}

// A press, a walk in steps to where it's let go, and the release.
void drag(QWidget *w, QPointF from, QPointF to, int steps = 8) {
    mouse(w, QEvent::MouseButtonPress, from, Qt::LeftButton);
    for (int i = 1; i <= steps; ++i)
        mouse(w, QEvent::MouseMove, from + (to - from) * (qreal(i) / steps), Qt::LeftButton);
    mouse(w, QEvent::MouseButtonRelease, to, Qt::NoButton);
}

void click(QWidget *w, QPointF at) {
    mouse(w, QEvent::MouseButtonPress, at, Qt::LeftButton);
    mouse(w, QEvent::MouseButtonRelease, at, Qt::NoButton);
}

// Fails the test on any warning Qt logs while it runs.
QStringList *g_warnings = nullptr;
QtMessageHandler g_previous = nullptr;
void collect(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    if (g_warnings && type != QtDebugMsg && type != QtInfoMsg)
        *g_warnings << message;
    g_previous(type, context, message);
}

} // namespace

class OrigamiTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_home;
    Theme *m_theme = nullptr;
    Settings *m_settings = nullptr;

private slots:
    void initTestCase() {
        // A temp theme and settings, never the desktop's; motion off so
        // springs land at once, unless a test turns it back on.
        m_theme = new Theme(m_home.filePath("theme"), this);
        m_settings = new Settings(m_home.filePath("style.json"), this);
        m_settings->set("interface.motion", "off");
        Style::get().install(m_theme, m_settings);
    }

    void init() {
        m_settings->set("interface.motion", "off");
    }

    void settingsClampAndRefuse() {
        QTemporaryDir dir;
        Settings s(dir.filePath("settings.json"));
        QCOMPARE(s.intValue("windows.gapsIn"), 5);
        QVERIFY(s.set("windows.gapsIn", 400));
        QCOMPARE(s.intValue("windows.gapsIn"), 40);
        QVERIFY(!s.set("bar.style", "zigzag"));
        QCOMPARE(s.text("bar.style"), QString("strip"));
        QVERIFY(!s.set("no.such.key", 1));
    }

    void settingsUndoOneGestureAtATime() {
        QTemporaryDir dir;
        Settings s(dir.filePath("settings.json"));
        // Turning a dial is many steps on one key: one undo takes it all back.
        for (int v = 6; v <= 12; ++v)
            s.set("windows.gapsIn", v);
        s.set("bar.style", "island");
        QCOMPARE(s.undo(), QString("bar.style"));
        QCOMPARE(s.text("bar.style"), QString("strip"));
        QCOMPARE(s.undo(), QString("windows.gapsIn"));
        QCOMPARE(s.intValue("windows.gapsIn"), 5);
        QVERIFY(!s.canUndo());
        QCOMPARE(s.redo(), QString("windows.gapsIn"));
        QCOMPARE(s.intValue("windows.gapsIn"), 12);
        // A new change forgets what could be redone.
        s.set("glass.enabled", false);
        QVERIFY(!s.canRedo());
    }

    void settingsSaveAndLoad() {
        QTemporaryDir dir;
        const QString path = dir.filePath("origami/settings.json");
        {
            Settings s(path);
            s.set("bar.position", "left");
            s.set("glass.opacity", 70);
            QVERIFY(s.flush());
        }
        Settings again(path);
        QCOMPARE(again.text("bar.position"), QString("left"));
        QCOMPARE(again.intValue("glass.opacity"), 70);
        QVERIFY(again.problem().isEmpty());
    }

    void settingsSayWhenTheFileIsBroken() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("settings.json"), "{ not json"));
        Settings s(dir.filePath("settings.json"));
        QVERIFY(!s.problem().isEmpty());
        QCOMPARE(s.text("bar.style"), QString("strip"));
        // Nothing is written over it until something changes.
        QFile file(dir.filePath("settings.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("{ not json"));
    }

    void springsSettleAndSnapWithMotionOff() {
        m_settings->set("interface.motion", "full");
        Spring spring;
        spring.setTarget(1);
        QVERIFY(spring.moving());
        QTRY_VERIFY(!spring.moving());
        QCOMPARE(spring.value(), 1.0);
        m_settings->set("interface.motion", "off");
        spring.setTarget(0);
        QVERIFY(!spring.moving());
        QCOMPARE(spring.value(), 0.0);
    }

    void foldSwitchFoldsOnClickAndSpace() {
        FoldSwitch fold;
        fold.resize(68, 68);
        QSignalSpy toggled(&fold, &FoldSwitch::toggled);
        click(&fold, QPointF(34, 34));
        QVERIFY(fold.isChecked());
        QTest::keyClick(&fold, Qt::Key_Space);
        QVERIFY(!fold.isChecked());
        QCOMPARE(toggled.count(), 2);
        // Set from outside (an undo), it says nothing.
        fold.setChecked(true);
        QCOMPARE(toggled.count(), 2);
    }

    void dialTurnsWithKeysAndWheel() {
        Dial dial;
        dial.resize(150, 150);
        dial.setRange(0, 40);
        dial.setValue(5);
        QSignalSpy spy(&dial, &Dial::valueChanged);
        QTest::keyClick(&dial, Qt::Key_Up);
        QCOMPARE(dial.value(), 6);
        QTest::keyClick(&dial, Qt::Key_End);
        QCOMPARE(dial.value(), 40);
        QTest::keyClick(&dial, Qt::Key_Up);
        QCOMPARE(dial.value(), 40);
        QTest::keyClick(&dial, Qt::Key_Home);
        QCOMPARE(dial.value(), 0);
        QWheelEvent wheel(QPointF(75, 75), dial.mapToGlobal(QPointF(75, 75)), QPoint(), QPoint(0, 120), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&dial, &wheel);
        QVERIFY(dial.value() > 0);
        QVERIFY(spy.count() >= 4);
    }

    void specimenPicksWithKeysAndClicks() {
        SpecimenPicker picker;
        picker.resize(600, 180);
        const auto none = [](QPainter &, const QRectF &, bool) {};
        picker.setOptions({{"a", "A", none}, {"b", "B", none}, {"c", "C", none}});
        picker.setCurrent("a");
        QSignalSpy spy(&picker, &SpecimenPicker::picked);
        QTest::keyClick(&picker, Qt::Key_Right);
        QCOMPARE(picker.current(), QString("b"));
        click(&picker, picker.cardRect(2).center());
        QCOMPARE(picker.current(), QString("c"));
        QCOMPARE(spy.count(), 2);
        QCOMPARE(spy.last().first().toString(), QString("c"));
    }

    void stageGapsFollowTheHand() {
        Stage stage;
        stage.resize(520, 330);
        stage.setGapsIn(5);
        const QList<QRectF> w = stage.windowRects();
        const QPointF gap((w[0].right() + w[1].left()) / 2, w[0].center().y());
        QCOMPARE(stage.partAt(gap), Stage::Inner);
        QSignalSpy spy(&stage, &Stage::gapsInChanged);
        drag(&stage, gap, gap + QPointF(30, 0));
        // It asks for the new gap; the setting it's bound to sets it back.
        QVERIFY(spy.count() > 0);
        QVERIFY(spy.last().first().toInt() > 5);
    }

    void barPlacerDropsOnTheNearestEdge() {
        BarPlacer placer;
        placer.resize(300, 200);
        placer.setEdge("top");
        QSignalSpy spy(&placer, &BarPlacer::placed);
        const QRectF screen = placer.screenRect();
        drag(&placer, placer.barRect("top").center(), QPointF(screen.center().x(), screen.bottom() - 4));
        QCOMPARE(placer.edge(), QString("bottom"));
        QCOMPARE(spy.count(), 1);
        QTest::keyClick(&placer, Qt::Key_Left);
        QCOMPARE(placer.edge(), QString("left"));
    }

    void desktopMapFocusesAndMoves() {
        DemoOrigamiClient client;
        DesktopMap map(&client);
        map.resize(640, 330);
        const auto &windows = client.state().windows;
        QString shown;
        for (const auto &w : windows)
            if (!map.windowRect(w.id).isEmpty()) {
                shown = w.id;
                break;
            }
        QVERIFY(!shown.isEmpty());
        click(&map, map.windowRect(shown).center());
        QCOMPARE(client.calls.last(), "focusWindow " + shown);
        QVERIFY(!map.chipRect("3").isEmpty());
        click(&map, map.chipRect("3").center());
        QCOMPARE(client.calls.last(), QString("focusWorkspace 3"));
        // Re-read: focusing changed what's shown.
        QString moving;
        for (const auto &w : client.state().windows)
            if (!map.windowRect(w.id).isEmpty())
                moving = w.id;
        QVERIFY(!moving.isEmpty());
        drag(&map, map.windowRect(moving).center(), map.chipRect("1").center());
        QCOMPARE(client.calls.last(), "moveWindow " + moving + " 1");
    }

    void clientReadsOrigamidsState() {
        bool ok = false;
        const auto state = OrigamiClient::parse(R"({"compositor":"hyprland","monitors":[{"name":"DP-1","x":0,"y":0,"width":1920,"height":1080,"focused":true,"workspace":"1"}],
            "workspaces":[{"id":"1","name":"1","monitor":"DP-1","windows":1,"active":true}],
            "windows":[{"id":"0xa","title":"t","app_id":"kitty","workspace":"1","monitor":"DP-1","x":0,"y":0,"width":10,"height":10,"focused":true}]})",
                                                &ok);
        QVERIFY(ok);
        QCOMPARE(state.monitors.size(), 1);
        QCOMPARE(state.windows.first().appId, QString("kitty"));
        OrigamiClient::parse("nope", &ok);
        QVERIFY(!ok);
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/main.cpp")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void uptimeCountsFromBoot() {
        DemoOrigamiClient client;
        UptimeClock clock(&client);
        clock.resize(340, 150);
        clock.show();
        // The demo machine started 3 days, 4 hours and 17 minutes ago.
        QCOMPARE(clock.shown(), (QList<int>{3, 4, 17}));
    }

    void themesAreReadFromOrigamid() {
        bool ok = false;
        const auto t = OrigamiClient::parseThemes(R"({"omarchy":true,"current":"b","themes":[
            {"id":"a","name":"A","current":false,"light":true,"user":false,"colors":{"accent":"#112233","bad":"nope"},"preview":null},
            {"id":"b","name":"B","current":true,"light":false,"user":true,"colors":{},"preview":"/x/preview.png"}]})",
                                                  &ok);
        QVERIFY(ok);
        QVERIFY(t.omarchy);
        QCOMPARE(t.list.size(), 2);
        QCOMPARE(t.list[0].color("accent"), QColor("#112233"));
        QVERIFY(!t.list[0].colors.contains("bad"));
        QVERIFY(t.list[0].light && t.list[1].current && t.list[1].user);
        QCOMPARE(t.list[1].preview, QString("/x/preview.png"));
    }

    void shelfPutsOnThemesByClickAndKey() {
        DemoOrigamiClient client;
        ThemeShelf shelf(&client);
        shelf.resize(900, 196);
        shelf.show();
        QSignalSpy applied(&client, &OrigamiClient::themeApplied);
        click(&shelf, shelf.cardRect(1).center());
        QCOMPARE(client.calls.last(), QString("setTheme fjord"));
        QCOMPARE(client.themes().current, QString("fjord"));
        QCOMPARE(applied.last().at(1).toString(), QString("ember"));
        // Clicking the theme already on does nothing.
        click(&shelf, shelf.cardRect(1).center());
        QCOMPARE(client.calls.size(), 1);
        shelf.setFocus();
        QTest::keyClick(&shelf, Qt::Key_Right);
        QCOMPARE(shelf.focusIndex(), 2);
        QTest::keyClick(&shelf, Qt::Key_Return);
        QCOMPARE(client.calls.last(), QString("setTheme paper-moon"));
    }

    void windowOpensCleanAndAnswersTheKeyboard() {
        QStringList warnings;
        g_warnings = &warnings;
        g_previous = qInstallMessageHandler(collect);

        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Settings settings(dir.filePath("settings.json"));
        settings.set("interface.motion", "off");
        Style::get().install(m_theme, &settings);
        DemoOrigamiClient client;
        {
            MainWindow window(&settings, &client);
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            window.activateWindow();
            QVERIFY(QTest::qWaitForWindowActive(&window));
            QCOMPARE(window.page(), 0);

            QTest::keyClick(&window, Qt::Key_3);
            QCOMPARE(window.page(), 2);
            QCOMPARE(window.pages()->current(), 2);
            QCOMPARE(window.pageId(2), QString("windows"));
            QTest::keyClick(&window, Qt::Key_PageDown, Qt::ControlModifier);
            QCOMPARE(window.page(), 3);

            QTest::keyClick(&window, Qt::Key_Question, Qt::ShiftModifier);
            QVERIFY(window.help()->isOpen());
            QTest::keyClick(&window, Qt::Key_Escape);
            QVERIFY(!window.help()->isOpen());

            // A change says so, and Ctrl+Z takes it back.
            settings.set("glass.enabled", false);
            QVERIFY(window.toast()->showing());
            QCOMPARE(window.toast()->text(), QString("Glass off"));
            QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);
            QVERIFY(settings.boolValue("glass.enabled"));
            QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
            QVERIFY(!settings.boolValue("glass.enabled"));

            // A theme put on says so, and Ctrl+Z puts the last one back.
            client.setTheme("moss");
            QCOMPARE(window.toast()->text(), QString("Wearing Moss"));
            QTest::keyClick(&window, Qt::Key_Z, Qt::ControlModifier);
            QCOMPARE(client.themes().current, QString("ember"));
            QCOMPARE(client.calls.last(), QString("setTheme ember"));
            // When Omarchy can't, the toast says why and offers no undo.
            client.themesWork = false;
            client.setTheme("lilac");
            QVERIFY(window.toast()->text().startsWith("Couldn't put on Lilac"));
            QCOMPARE(client.themes().current, QString("ember"));

            // Origami's bar is a module: the Bar page's switch adds it, and
            // saved settings ask origamid to bring modules in line.
            window.goTo(1);
            auto *barSwitch = window.pages()->page(1)->findChild<FoldRow *>();
            QVERIFY(barSwitch);
            QVERIFY(barSwitch->isEnabled());
            barSwitch->fold()->flip();
            QCOMPARE(client.calls.last(), QString("setModule origami.bar on"));
            QVERIFY(client.module("origami.bar").enabled);
            QCOMPARE(window.toast()->text(), QString("Origami bar is on"));
            settings.set("bar.autohide", true);
            QVERIFY(settings.flush());
            QCOMPARE(client.calls.last(), QString("syncModules"));

            // Every page draws.
            for (int i = 0; i < window.pageCount(); ++i) {
                window.goTo(i);
                QVERIFY(!window.grab().isNull());
            }
        }
        Style::get().install(m_theme, m_settings);
        QCoreApplication::removeTranslator(&translator);
        qInstallMessageHandler(g_previous);
        g_warnings = nullptr;
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }
};

QTEST_MAIN(OrigamiTests)
#include "origami_tests.moc"
