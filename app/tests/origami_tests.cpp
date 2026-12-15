#include "localchat.h"
#include <QTcpServer>
#include <QTcpSocket>
#include <QPushButton>
#include <QTextEdit>
#include <QComboBox>
#include <QSlider>
#include <memory>
#include <QDir>
#include <QVBoxLayout>
#include <QScrollArea>
#include <QScrollBar>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMouseEvent>
#include <QProcess>
#include <QRegularExpression>
#include <QShortcut>
#include <QSignalSpy>
#include <QPlainTextEdit>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "appcolours.h"
#include "appspage.h"
#include "disabled.h"
#include "barplacer.h"
#include "chrome.h"
#include "desktopmap.h"
#include "dial.h"
#include "displaymanager.h"
#include "extras.h"
#include "flyoutview.h"
#include "foldswitch.h"
#include "home.h"
#include "liquidcard.h"
#include "pages.h"
#include "prismmark.h"
#include "mainwindow.h"
#include "motion.h"
#include "movingbrowser.h"
#include "origamiclient.h"
#include "ownlayouts.h"
#include "prefixkeys.h"
#include "rail.h"
#include "search.h"
#include "settings.h"
#include "shellcard.h"
#include "shortcutspage.h"
#include "solidapps.h"
#include "themecatalog.h"
#include "thememanager.h"
#include <QMenu>
#include <QToolButton>
#include "wallpaperpage.h"
#include "wallpaperlibrary.h"
#include <QDialog>
#include "specimen.h"
#include "spotlightview.h"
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
    write(command, "#!/bin/sh\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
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

// Records what Spotlight would run instead of running it.
class FakeRunner : public Runner {
public:
    void run(const Hit &hit, OrigamiClient *) override { ran << hit; }
    void act(const Hit &hit, const QString &action, OrigamiClient *client) override {
        if (action == "open")
            run(hit, client);
        else
            acted << action + " " + hit.title;
    }
    QList<Hit> ran;
    QStringList acted;
};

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
        QCOMPARE(s.intValue("frames.gapsIn"), 5);
        QVERIFY(s.set("frames.gapsIn", 400));
        QCOMPARE(s.intValue("frames.gapsIn"), 40);
        QVERIFY(!s.set("bar.style", "zigzag"));
        QCOMPARE(s.text("bar.style"), QString("strip"));
        QVERIFY(!s.set("no.such.key", 1));
        // Free-text settings each take only what they can be.
        QVERIFY(s.set("themes.day", "tokyo-night"));
        QCOMPARE(s.text("themes.day"), QString("tokyo-night"));
        QVERIFY(!s.set("themes.night", "../etc"));
        QVERIFY(s.set("themes.dayStarts", "06:30"));
        QCOMPARE(s.text("themes.dayStarts"), QString("06:30"));
        QVERIFY(!s.set("themes.nightStarts", "25:00"));
        QVERIFY(s.set("apps.accent", "#FF8800"));
        QCOMPARE(s.text("apps.accent"), QString("#ff8800"));
        QVERIFY(s.set("apps.accent", ""));
        QVERIFY(!s.set("apps.background", "red; color: x"));
    }

    void settingsUndoOneGestureAtATime() {
        QTemporaryDir dir;
        Settings s(dir.filePath("settings.json"));
        // Turning a dial is many steps on one key: one undo takes it all back.
        for (int v = 6; v <= 12; ++v)
            s.set("frames.gapsIn", v);
        s.set("bar.style", "island");
        QCOMPARE(s.undo(), QString("bar.style"));
        QCOMPARE(s.text("bar.style"), QString("strip"));
        QCOMPARE(s.undo(), QString("frames.gapsIn"));
        QCOMPARE(s.intValue("frames.gapsIn"), 5);
        QVERIFY(!s.canUndo());
        QCOMPARE(s.redo(), QString("frames.gapsIn"));
        QCOMPARE(s.intValue("frames.gapsIn"), 12);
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

    void dialDragLocksDirectionAndStopsOnRelease() {
        Dial dial;
        dial.resize(220, 28);
        dial.setRange(0, 100);
        dial.setValue(50);
        // Track spans x=10..210 (200px). Clicking x=150 jumps straight to 70.
        QTest::mousePress(&dial, Qt::LeftButton, {}, {150, 14});
        QCOMPARE(dial.value(), 70);
        QTest::mouseMove(&dial, {170, 14});
        QCOMPARE(dial.value(), 80);
        QTest::mouseRelease(&dial, Qt::LeftButton, {}, {170, 14});
        QCOMPARE(dial.value(), 80);
        // Shift drag applies 5x fine precision relative to the press point.
        QTest::mousePress(&dial, Qt::LeftButton, Qt::ShiftModifier, {170, 14});
        QMouseEvent fine(QEvent::MouseMove, QPointF(120, 14), QPointF(120, 14),
                         Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
        QCoreApplication::sendEvent(&dial, &fine);
        QTest::mouseRelease(&dial, Qt::LeftButton, Qt::ShiftModifier, {120, 14});
        QCOMPARE(dial.value(), 75);
    }

    void styleReflectsGlassThemeLive() {
        Style &st = Style::get();
        QSignalSpy changed(&st, &Style::changed);
        st.setGlassModuleEnabled(true);
        m_settings->set("glass.enabled", true);
        m_settings->set("glass.style", "liquid");
        m_settings->set("glass.opacity", 82);
        QVERIFY(st.glassActive());
        QVERIFY(st.windowGround().alpha() < 255);
        QVERIFY(st.cardSurface().alpha() < 255);
        const int before = changed.count();
        m_settings->set("glass.enabled", false);
        QVERIFY(changed.count() > before);
        QVERIFY(!st.glassActive());
        QCOMPARE(st.windowGround().alpha(), 255);
        QCOMPARE(st.cardSurface().alpha(), 255);
        m_settings->set("glass.enabled", true);
        st.setGlassModuleEnabled(false);
        QVERIFY(!st.glassActive());
        QCOMPARE(st.windowGround().alpha(), 255);
        st.setGlassModuleEnabled(true);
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

    void wallpaperColoursWinWhileTheyExist() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "accent = \"#112233\"\nbackground = \"#000000\"\n"));
        Theme theme(dir.path());
        const QColor darkAccent = theme.accent();
        QVERIFY(darkAccent.lightness() > QColor("#112233").lightness());
        QVERIFY(Theme::readableAccent(QColor("#eac16c"), Qt::white).lightness() < QColor("#eac16c").lightness());
        const QString own = dir.path() + "/origami/wallpaper-colors.toml";
        theme.setOverlay(own);
        QVERIFY(QDir(dir.path()).mkpath("origami"));
        QVERIFY(write(own, "mode = \"light\"\naccent = \"#904a46\"\nbackground = \"#fff8f7\"\n"));
        QTRY_COMPARE(theme.accent(), QColor("#904a46"));
        QVERIFY(theme.light());
        QVERIFY(QFile::remove(own));
        QTRY_COMPARE(theme.accent(), darkAccent);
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
        const QString shellSources = QDir(sources).cleanPath(sources + "/../../shell/src");
        QStringList problems;
        QMap<QString, bool> used = translatables(sources, &problems);
        if (QDir(shellSources).exists()) {
            const QMap<QString, bool> shellUsed = translatables(shellSources, &problems);
            for (auto it = shellUsed.begin(); it != shellUsed.end(); ++it)
                used.insert(it.key(), used.value(it.key(), false) || it.value());
        }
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
        const auto t = OrigamiClient::parseThemes(R"({"omarchy":true,"current":"b","archived":["old"],"themes":[
            {"id":"a","name":"A","current":false,"light":true,"user":false,"colors":{"accent":"#112233","bad":"nope"},"preview":null},
            {"id":"b","name":"B","current":true,"light":false,"user":true,"colors":{},"preview":"/x/preview.png"}]})",
                                                  &ok);
        QVERIFY(ok);
        QVERIFY(t.omarchy);
        QCOMPARE(t.archived, QStringList{"old"});
        QCOMPARE(t.list.size(), 2);
        QCOMPARE(t.list[0].color("accent"), QColor("#112233"));
        QVERIFY(!t.list[0].colors.contains("bad"));
        QVERIFY(t.list[0].light && t.list[1].current && t.list[1].user);
        QCOMPARE(t.list[1].preview, QString("/x/preview.png"));
    }

    void installedThemesFilterHideRestoreAndApply() {
        DemoOrigamiClient client;
        QTemporaryDir home;
        Settings settings(home.filePath("settings.json"));
        ThemeManager manager(&client, &settings);
        auto *search = manager.findChild<QLineEdit *>("themeSearch");
        QVERIFY(search);
        search->setText(" FJORD ");
        TileGrid *grid = nullptr;
        for (auto *candidate : manager.findChildren<TileGrid *>())
            if (candidate->tile("fjord"))
                grid = candidate;
        QVERIFY(grid);
        QCOMPARE(grid->tiles().size(), 1);
        auto *more = grid->tile("fjord")->findChild<QToolButton *>();
        QVERIFY(more && more->menu());
        more->menu()->actions().last()->trigger();
        QCOMPARE(settings.text("themes.hidden"), QString("fjord"));
        QVERIFY(grid->tiles().isEmpty());
        QVERIFY(client.calls.isEmpty());
        settings.undo();
        QVERIFY(grid->tile("fjord"));
        QTest::keyClick(grid->tile("fjord"), Qt::Key_Return);
        QCOMPARE(client.themes().current, QString("fjord"));
        QVERIFY(!grid->tile("fjord")->findChild<QToolButton *>()->menu()->actions().last()->isEnabled());
        settings.set("themes.hidden", "fjord");
        QVERIFY(grid->tile("fjord"));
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


    void prismTurnsOnlyWithFullMotion() {
        PrismMark mark;
        mark.resize(44, 44);
        mark.show();
        QVERIFY(QTest::qWaitForWindowExposed(&mark));
        // Motion off (the tests' default): still, even when poked.
        const qreal still = mark.turn();
        mark.flap();
        QTest::qWait(80);
        QCOMPARE(mark.turn(), still);
        m_settings->set("interface.motion", "full");
        QTRY_VERIFY(mark.turn() != still);
        const qreal turning = mark.turn();
        mark.hide();
        QTest::qWait(60);
        QCOMPARE(mark.turn(), turning);
        m_settings->set("interface.motion", "off");
    }

    void displaysReadAsOmarchyListsThem() {
        bool ok = false;
        const auto list = OrigamiClient::parseDisplays(
            R"([{"name":"DP-3","width":2560,"height":1440,"refreshRate":279.961,"scale":1.25,"x":1920,"y":0,"transform":1,
                 "availableModes":["2560x1440@279.96Hz","2560x1440@60.00Hz","2560x1440@279.96Hz"]},
                {"name":"","width":1,"height":1},{"name":"DP-4","width":0,"height":1080}])",
            &ok);
        QVERIFY(ok);
        // Nameless or sizeless entries are dropped, repeated modes once.
        QCOMPARE(list.size(), 1);
        const auto &d = list.first();
        QCOMPARE(d.modes.size(), 2);
        QCOMPARE(d.mode(), QString("2560x1440@279.96Hz"));
        // Scaled, then turned a quarter.
        QCOMPARE(d.logical(), QSize(1152, 2048));
        OrigamiClient::parseDisplays("not json", &ok);
        QVERIFY(!ok);
        // Only scales that give whole pixels, and the one in use.
        OrigamiClient::Display odd = d;
        odd.width = 1920;
        odd.height = 1080;
        odd.scale = 1.1;
        const auto scales = DisplayManager::scalesFor(odd);
        QVERIFY(scales.contains(1.25));
        QVERIFY(scales.contains(1.5));
        QVERIFY(!scales.contains(1.75));
        QVERIFY(scales.contains(1.1));
    }

    void displayDragKeepsCanvasStable() {
        DemoOrigamiClient client;
        DisplayArranger canvas(&client);
        canvas.resize(900, 220);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        QSignalSpy arranged(&canvas, &DisplayArranger::arranged);
        const QRectF left = canvas.tileRect("DP-1");
        const QRectF right = canvas.tileRect("HDMI-A-1");
        const QPoint grab = left.center().toPoint();
        QTest::mousePress(&canvas, Qt::LeftButton, {}, grab);
        QTest::mouseMove(&canvas, grab + QPoint(2, 1));
        QCOMPARE(canvas.tileRect("DP-1"), left);
        const QPoint delta(180, 70);
        QTest::mouseMove(&canvas, grab + delta);
        QCOMPARE(canvas.tileRect("DP-1"), left.translated(delta));
        QCOMPARE(canvas.tileRect("HDMI-A-1"), right);
        QTest::keyClick(&canvas, Qt::Key_Escape);
        QTest::mouseRelease(&canvas, Qt::LeftButton, {}, grab + delta);
        QCOMPARE(canvas.tileRect("DP-1"), left);
        QCOMPARE(arranged.count(), 0);

        QTest::mousePress(&canvas, Qt::LeftButton, {}, grab);
        QTest::mouseMove(&canvas, grab + QPoint(0, 40));
        QCOMPARE(arranged.count(), 0);
        QTest::mouseRelease(&canvas, Qt::LeftButton, {}, grab + QPoint(0, 40));
        QCOMPARE(arranged.count(), 1);
    }

    void displaysSnapEdgeToEdge() {
        DemoOrigamiClient client;
        auto all = client.displays();
        // Dropped overlapping the first, it lands touching its nearest side.
        QCOMPARE(DisplayArranger::snap(all, "HDMI-A-1", {2400, 500}), QPoint(2560, 500));
        // Near the middle, the middles line up.
        QCOMPARE(DisplayArranger::snap(all, "HDMI-A-1", {2700, 200}), QPoint(2560, 180));
        // Near the top edge, the tops line up.
        QCOMPARE(DisplayArranger::snap(all, "HDMI-A-1", {2700, 30}), QPoint(2560, 0));
        // Dragged under it, it sits below.
        QCOMPARE(DisplayArranger::snap(all, "HDMI-A-1", {900, 1500}), QPoint(900, 1440));
        // Layouts start at 0,0 whatever was dragged left of it.
        all[1].x = -1920;
        all[1].y = 100;
        QCOMPARE(DisplayArranger::layout(all), QString("DP-1=1920x0 HDMI-A-1=0x100"));
    }

    void shellsReadAsOrigamidListsThem() {
        bool ok = false;
        QByteArray json = "[{'id':'tide-island','name':'Tide Island','description':'d',"
                          "'repo':'https://github.com/enhaoswen/Tide-island',"
                          "'commit':'b8932f4a45ef1ab9b3d4b4807e37c010d457a334','licence':'GPL-3.0-only',"
                          "'needs':['quickshell','cliphist'],'missing':['cliphist'],'fits':true,"
                          "'installed':true,'update':false,'running':true,'at_login':true}]";
        json.replace('\'', '"');
        const auto shells = OrigamiClient::parseShells(json, &ok);
        QVERIFY(ok);
        QCOMPARE(shells.size(), 1);
        QCOMPARE(shells[0].missing, QStringList{"cliphist"});
        QVERIFY(shells[0].running && shells[0].atLogin && shells[0].installed);
        OrigamiClient::parseShells("{}", &ok);
        QVERIFY(!ok);
    }

    void shellCommandsAreReviewedOnRequest() {
        struct Client : DemoOrigamiClient {
            QString reviewed;
            void checkShell(const QString &input) override { reviewed = input; }
        } client;
        ShellList list(&client);
        auto *input = list.findChild<QPlainTextEdit *>();
        QVERIFY(input);
        QVERIFY(input->height() <= input->fontMetrics().lineSpacing() * 3);
        auto *review = input->parentWidget()->findChild<PaperButton *>();
        QVERIFY(review);
        QVERIFY(!review->isEnabled());
        const QString commands = "curl -fLO https://github.com/test/isle/releases/latest/download/source.tar.xz\n./install.sh";
        input->setPlainText(commands);
        QVERIFY(review->isEnabled());
        QVERIFY(client.reviewed.isEmpty());
        emit review->clicked();
        QCOMPARE(client.reviewed, commands);
        input->clear();
        QVERIFY(client.reviewed.isEmpty());
    }

    void shellsAskBeforeInstallingAndRemoving() {
        DemoOrigamiClient client;
        ShellList list(&client);
        list.resize(760, 520);
        list.show();
        QVERIFY(QTest::qWaitForWindowExposed(&list));
        ShellCard *card = list.card("drift");
        QVERIFY(card);
        QVERIFY(card->button("install")->isVisible());
        QVERIFY(!card->button("remove")->isVisible());

        // Missing packages: asked first, and "Not now" changes nothing.
        emit card->button("install")->clicked();
        QVERIFY(card->asking().contains("qt6-websockets, cliphist"));
        emit card->button("no")->clicked();
        QVERIFY(card->asking().isEmpty());
        QVERIFY(!client.calls.contains("changePackages install qt6-websockets,cliphist"));

        // Yes: packages in a terminal, then built with them remembered.
        emit card->button("install")->clicked();
        emit card->button("yes")->clicked();
        QVERIFY(client.calls.contains("changePackages install qt6-websockets,cliphist"));
        QCOMPARE(client.calls.last(), QString("installShell drift qt6-websockets,cliphist"));
        QVERIFY(client.shell("drift").installed);
        QVERIFY(card->button("start")->isVisible());
        QVERIFY(card->atLogin()->isVisible());

        emit card->button("start")->clicked();
        QCOMPARE(client.calls.last(), QString("runShell drift on"));
        QVERIFY(card->button("stop")->isVisible());
        card->atLogin()->flip();
        QCOMPARE(client.calls.last(), QString("setShellAtLogin drift on"));

        // Remove asks, then offers what nothing else needs.
        emit card->button("remove")->clicked();
        QVERIFY(card->asking().startsWith("Remove Drift Island?"));
        emit card->button("yes")->clicked();
        QVERIFY(client.calls.contains("shellLeftovers drift"));
        QVERIFY(client.calls.contains("removeShell drift"));
        QVERIFY(!client.shell("drift").installed);
        QVERIFY(card->asking().contains("cliphist"));
        emit card->button("yes")->clicked();
        QCOMPARE(client.calls.last(), QString("changePackages remove cliphist"));
        QVERIFY(card->button("install")->isVisible());
    }

    void themeCatalogOffersPalettesUnderAdvanced() {
        DemoOrigamiClient client;
        QWidget host;
        auto *col = new QVBoxLayout(&host);
        auto *catalog = new ThemeCatalog(&client);
        col->addWidget(catalog);
        host.resize(1000, 900);
        host.show();
        QVERIFY(!catalog->sources()->isVisible());
        catalog->setSourcesShown(true);
        QVERIFY(catalog->sources()->isVisible());
        emit catalog->sources()->picked("tinted");
        QVERIFY(client.calls.last().startsWith("searchPalettes tinted"));
        QCOMPARE(catalog->results()->tiles().size(), 4);
        QVERIFY(catalog->status().contains("Tinted Theming"));
        catalog->choose("tinted:harbour-fog");
        emit catalog->install()->clicked();
        QCOMPARE(client.calls.last(), QString("installCatalogTheme tinted:harbour-fog"));
        // Turned off again, it goes back to the catalog.
        catalog->setSourcesShown(false);
        QCOMPARE(catalog->source(), QString());
        QVERIFY(client.calls.last().startsWith("searchCatalog"));
    }

    void ownSnapLayoutsAreMadeSavedAndRemoved() {
        // Columns scale to the whole width; the last splits into rows.
        const auto z = OwnLayouts::zones("2 1", 2);
        QCOMPARE(z.size(), 3);
        QCOMPARE(z[0].right(), 2.0 / 3);
        QCOMPARE(z[2], QRectF(QPointF(2.0 / 3, 0.5), QPointF(1, 1)));
        QVERIFY(OwnLayouts::zones("50 x", 1).isEmpty());
        QVERIFY(OwnLayouts::zones("97 3", 1).isEmpty());
        QVERIFY(OwnLayouts::zones("", 1).isEmpty());

        QTemporaryDir config;
        qputenv("XDG_CONFIG_HOME", config.path().toUtf8());
        DemoOrigamiClient client;
        OwnLayouts own(&client);
        QStringList problems;
        connect(&own, &OwnLayouts::said, &own, [&](const QString &m, bool p) {
            if (p)
                problems << m;
        });
        own.nameField()->setText("halves");
        QVERIFY(!own.add());
        own.nameField()->setText("Wide left");
        own.columnsField()->setText("70 30");
        QVERIFY(own.add());
        QCOMPARE(problems.size(), 1);
        const auto saved = OwnLayouts::load();
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved[0].name, QString("Wide left"));
        QCOMPARE(saved[0].zones.size(), 2);
        own.nameField()->setText("Wide left");
        QVERIFY(!own.add());
        QVERIFY(own.removeButton("Wide left"));
        own.remove("Wide left");
        QVERIFY(OwnLayouts::load().isEmpty());
        qunsetenv("XDG_CONFIG_HOME");
    }

    void appColoursPickASchemeAndColours() {
        QTemporaryDir dir;
        Settings s(dir.filePath("settings.json"));
        DemoOrigamiClient client;
        QWidget host;
        auto *col = new QVBoxLayout(&host);
        col->addWidget(Pages::appColours(&s, &client));
        host.resize(1000, 700);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *scheme = host.findChild<SpecimenPicker *>("appScheme");
        auto *matugenBox = host.findChild<QWidget *>("appMatugen");
        auto *browserRow = host.findChild<QWidget *>("appBrowserRow");
        auto *toggle = host.findChild<FoldRow *>("appColoursToggle");
        QVERIFY(scheme && matugenBox && browserRow && toggle);
        QVERIFY(!scheme->isVisible());
        QVERIFY(!matugenBox->isVisible());
        QVERIFY(!browserRow->isVisible());
        QTest::mouseClick(toggle->fold(), Qt::LeftButton);
        QCOMPARE(s.text("apps.scheme"), QString("matugen"));
        QVERIFY(matugenBox->isVisible());
        QVERIFY(browserRow->isVisible());
        QCOMPARE(s.text("apps.matugenSource"), QString("wallpaper"));
        QCOMPARE(s.text("apps.matugenType"), QString("tonal-spot"));
        QVERIFY(s.boolValue("apps.browser"));
        for (int index : {1, 2, 0}) {
            QTest::mouseClick(scheme, Qt::LeftButton, {}, scheme->cardRect(index).center().toPoint());
            QCOMPARE(s.text("apps.scheme"), QStringList({"matugen", "light", "dark"}).at(index));
            QCOMPARE(matugenBox->isVisible(), index == 0);
        }
        QTest::mouseClick(toggle->fold(), Qt::LeftButton);
        QVERIFY(!client.module("origami.apps").enabled);
        QVERIFY(!scheme->isVisible());
        QVERIFY(!browserRow->isVisible());
        QVERIFY(!matugenBox->isVisible());
    }

    void customColourEditor() {
        QTemporaryDir dir;
        Settings s(dir.filePath("settings.json"));
        DemoOrigamiClient client;
        AppColours editor(&s, &client);
        auto *custom = &editor;
        custom->resize(950, 400);
        custom->show();
        QVERIFY(QTest::qWaitForWindowExposed(custom));
        // A swatch picks the theme's colour; the first is the theme's own again.
        QVERIFY(custom->shown() > 2);
        QTest::mouseClick(custom, Qt::LeftButton, {}, custom->swatchRect(2, 2).center().toPoint());
        QCOMPARE(s.text("apps.accent"), custom->swatches()[1].name());
        QTest::mouseClick(custom, Qt::LeftButton, {}, custom->swatchRect(2, 0).center().toPoint());
        QCOMPARE(s.text("apps.accent"), QString());
        // Typed: only a whole #rrggbb counts.
        custom->field(0)->setFocus();
        QTest::keyClicks(custom->field(0), "#F3EAD");
        QCOMPARE(s.text("apps.background"), QString());
        QTest::keyClicks(custom->field(0), "8");
        QCOMPARE(s.text("apps.background"), QString("#f3ead8"));
        // A pale ground under the theme's pale text is said to be hard to read.
        QVERIFY(custom->contrast() < 3);
        QVERIFY(client.module("origami.apps").fits);
    }

    void stillPicturesComeFromOpenverseOrPexels() {
        DemoOrigamiClient client;
        QWidget host;
        auto *col = new QVBoxLayout(&host);
        auto *still = new MovingBrowser(&client, MovingBrowser::Still);
        col->addWidget(still);
        host.resize(900, 700);
        host.show();
        QCOMPARE(still->provider(), QString("openverse"));
        QVERIFY(client.calls.contains("searchMoving openverse  1"));
        // An Openverse id has dashes; its tile still knows it's the background.
        const QString id = "7bcef141-5db4-4d4b-874d-0250c616894c";
        QList<OrigamiClient::MovingClip> clips{{"openverse", id, "Brook, by Jo (CC BY-SA)", "https://openverse.org/image/" + id, {}, {}}};
        emit client.movingFound("openverse", clips, false);
        WallTile *tile = still->results()->tile(id);
        QVERIFY(tile);
        // Results for another provider (e.g. a sibling MovingBrowser) must not wipe these tiles.
        emit client.movingFound("motionbgs", {{"motionbgs", "99", "Rain", "https://motionbgs.com/99", {}, {}}}, false);
        QVERIFY(still->results()->tile(id));
        emit tile->picked();
        QCOMPARE(client.calls.last(), "setMoving openverse " + id);
        QVERIFY(tile->isCurrent());
        // Pexels Photos asks for the key first, as Pexels Videos does.
        emit still->findChild<ChipRow *>()->picked("pexelsphoto");
        QCOMPARE(client.calls.last(), QString("searchMoving pexelsphoto  1"));
    }

    void loginScreenOnlyWhereThereIsOneToTheme() {
        QTemporaryDir dir;
        Settings settings(dir.filePath("settings.json"));
        DemoOrigamiClient client;
        client.setDemoLogin(false, true);
        std::unique_ptr<QWidget> page(Pages::lock(&settings, &client));
        page->resize(1000, 900);
        page->show();
        auto *row = page->findChild<FoldRow *>("loginRow");
        QVERIFY(row);
        QVERIFY(!row->isVisible());
        client.setDemoLogin(true, false);
        QVERIFY(row->isVisible());
        row->fold()->flip();
        QVERIFY(!client.calls.isEmpty());
        QCOMPARE(client.calls.last(), QString("setLogin 1"));
        QVERIFY(client.login().active);
    }

    void profilesSaveLoadAndForget() {
        DemoOrigamiClient client;
        QWidget host;
        auto *list = new ProfileList(&client, &host);
        host.resize(800, 500);
        host.show();
        QVERIFY(host.findChild<PaperButton *>("load:Evening"));
        list->name()->setText("  Night Owl ");
        emit host.findChild<PaperButton *>("saveProfile")->clicked();
        QCOMPARE(client.calls.last(), QString("saveProfile Night Owl"));
        QVERIFY(list->name()->text().isEmpty());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        emit host.findChild<PaperButton *>("load:Night Owl")->clicked();
        QCOMPARE(client.calls.last(), QString("loadProfile Night Owl"));
        emit host.findChild<PaperButton *>("forget:Evening")->clicked();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!host.findChild<PaperButton *>("load:Evening"));
    }

    void fontAndIconsGoThroughOmarchy() {
        DemoOrigamiClient client;
        AroundTheme around(&client);
        QCOMPARE(around.font()->current(), QString("JetBrainsMono Nerd Font"));
        emit around.icons()->picked("Arcade");
        QCOMPARE(client.calls.last(), QString("setChoice icons Arcade"));
        QCOMPARE(around.icons()->current(), QString("Arcade"));
    }

    void movingWallpapersAskForPexelsKeyAndPlay() {
        DemoOrigamiClient client;
        QWidget host;
        auto *browser = new MovingBrowser(&client, MovingBrowser::Moving, &host);
        host.resize(900, 700);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        QCOMPARE(client.calls.last(), QString("searchMoving motionbgs  1"));
        QCOMPARE(browser->results()->tiles().size(), 6);
        auto *chips = browser->findChild<ChipRow *>();
        emit chips->picked("pexels");
        auto *key = browser->findChildren<QLineEdit *>().last();
        QVERIFY(key->isVisibleTo(browser));
        QCOMPARE(key->echoMode(), QLineEdit::Password);
        QCOMPARE(browser->results()->tiles().size(), 0);
        key->setText("abc123");
        emit browser->findChild<PaperButton *>("savePexelsKey")->clicked();
        QVERIFY(key->text().isEmpty());
        QVERIFY(!key->isVisibleTo(browser));
        QCOMPARE(browser->results()->tiles().size(), 6);
        WallTile *first = browser->results()->tiles().first();
        emit first->picked();
        QCOMPARE(client.calls.last(), "setMoving pexels " + first->id());
        QVERIFY(first->isCurrent());
    }

    void importsAreCopiesAndDuplicatesShareOneFile() {
        QTemporaryDir dir;
        QImage picture(45, 32, QImage::Format_RGB32);
        picture.fill(Qt::red);
        const auto original = dir.filePath("sunset.png");
        QVERIFY(picture.save(original));
        const auto folder = dir.filePath("library");
        const auto name = WallpaperLibrary::importPicture(original, folder);
        QVERIFY(name.startsWith("local-"));
        QCOMPARE(WallpaperLibrary::importPicture(original, folder), name);
        QCOMPARE(QDir(folder).entryList(QDir::Files).size(), 1);
        QVERIFY(QFileInfo::exists(original));
        QVERIFY(WallpaperLibrary::importPicture(dir.filePath("missing.jpg"), folder).isEmpty());
    }

    void wallpapersSearchPickAndRemember() {
        DemoOrigamiClient client;
        QTemporaryDir config;
        WallpaperLibrary library(&client, nullptr, config.path());
        WallpaperBrowser browser(&client);
        QSignalSpy said(&browser, &WallpaperBrowser::said);
        QVERIFY(client.calls.filter("searchWallpapers").isEmpty());
        browser.resize(900, 1400);
        browser.show();
        QVERIFY(QTest::qWaitForWindowExposed(&browser));
        // Shown, it looks once.
        QCOMPARE(client.calls.filter("searchWallpapers"), QStringList{"searchWallpapers  top 1"});
        QCOMPARE(browser.results()->tiles().size(), 8);
        QVERIFY(browser.status().contains("24 pictures"));
        QVERIFY(library.grid()->tiles().isEmpty());

        // Words and an order.
        browser.field()->setText("sea");
        emit browser.sorts()->picked("latest");
        QCOMPARE(client.calls.last(), QString("searchWallpapers sea latest 1"));
        emit browser.more()->clicked();
        QCOMPARE(client.calls.last(), QString("searchWallpapers sea latest 2"));
        QCOMPARE(browser.results()->tiles().size(), 16);

        // Preview and save without replacing the desktop.
        const auto press = [&browser](const char *name) {
            for (auto *dialog : browser.findChildren<QDialog *>("discoverPreview"))
                if (dialog->isVisible()) {
                    emit dialog->findChild<PaperButton *>(name)->clicked();
                    return;
                }
            QFAIL("No open preview");
        };
        WallTile *first = browser.results()->tiles().first();
        emit first->picked();
        press("saveWallpaper");
        QCOMPARE(client.calls.last(), "saveWallpaper " + first->id());
        QVERIFY(!first->isCurrent());
        QCOMPARE(library.grid()->tiles().size(), 1);
        emit first->picked();
        press("applyWallpaper");
        QCOMPARE(client.calls.last(), "setWallpaper " + first->id());
        QVERIFY(first->isCurrent());
        QCOMPARE(library.grid()->tiles().size(), 1);
        QCOMPARE(said.last().first().toString(), QString("New background"));

        // Arrows move between tiles; Enter picks.
        WallTile *second = browser.results()->tiles().at(1);
        first->setFocus();
        QTest::keyClick(first, Qt::Key_Right);
        QVERIFY(second->hasFocus());
        QTest::keyClick(second, Qt::Key_Return);
        press("applyWallpaper");
        QCOMPARE(client.calls.last(), "setWallpaper " + second->id());
        QCOMPARE(library.grid()->tiles().size(), 2);

        // Selecting a saved image previews it without changing the desktop.
        auto *old = library.grid()->tile(first->id());
        QVERIFY(old && !old->isCurrent());
        const auto before = client.calls;
        emit old->picked();
        auto *preview = library.findChild<QDialog *>("wallpaperPreview");
        QVERIFY(preview);
        preview->findChild<QLineEdit *>()->setText("Sunrise over the water");
        emit preview->findChild<PaperButton *>("renameWallpaper")->clicked();
        emit preview->findChild<PaperButton *>("toggleFavourite")->clicked();
        QCOMPARE(client.calls, before);
        preview->reject();
        emit library.findChild<ChipRow *>("libraryFilter")->picked("favourites");
        QCOMPARE(library.grid()->tiles().size(), 1);
        WallpaperLibrary reopened(&client, nullptr, config.path());
        emit reopened.findChild<ChipRow *>("libraryFilter")->picked("favourites");
        QCOMPARE(reopened.grid()->tiles().first()->id(), first->id());
        QCOMPARE(reopened.grid()->tiles().first()->accessibleName(), QString("Sunrise over the water"));
        reopened.findChild<QLineEdit *>()->setText("no match");
        QVERIFY(reopened.grid()->tiles().isEmpty());
        emit library.findChild<ChipRow *>("libraryFilter")->picked("all");

        // A key opens collections.
        QVERIFY(!browser.collections()->isVisibleTo(&browser));
        client.setWallhavenAccount("sam", "abc123");
        QVERIFY(browser.collections()->isVisibleTo(&browser));
        emit browser.collections()->picked("7");
        QCOMPARE(client.calls.last(), QString("openCollection 7 1"));
        QCOMPARE(browser.results()->tiles().size(), 3);

        // A collection, or the downloaded ones, fold into a theme.
        QVERIFY(browser.themeFromCollection()->isVisibleTo(&browser));
        emit browser.themeFromCollection()->clicked();
        QCOMPARE(client.calls.last(), QString("makeTheme collection:7:Calm on"));
        QCOMPARE(said.last().first().toString(), QString("Made the theme wallhaven-calm and put it on"));
        emit library.findChild<PaperButton *>("libraryTheme")->clicked();
        QCOMPARE(client.calls.last(), QString("makeTheme downloaded on"));
        browser.search();
        QVERIFY(!browser.themeFromCollection()->isVisibleTo(&browser));
    }

    void wallpaperColoursAskForMatugenFirst() {
        DemoOrigamiClient client;
        client.setDemoMatugen(false);
        WallpaperColors card(&client);
        QSignalSpy said(&card, &WallpaperColors::said);
        QVERIFY(card.swatches().isEmpty());

        // No Matugen: asked first, and Not now changes nothing.
        emit card.modes()->picked("origami");
        QVERIFY(card.asking().contains("Matugen"));
        emit card.no()->clicked();
        QVERIFY(client.calls.filter("changePackages").isEmpty());
        QCOMPARE(client.colorsMode(), QString("off"));

        // Yes: installed, then on, remembering it was installed for this.
        emit card.modes()->picked("origami");
        emit card.yes()->clicked();
        QVERIFY(client.calls.contains("changePackages install matugen"));
        QCOMPARE(client.calls.last(), QString("setColorsMode origami matugen"));
        QCOMPARE(client.colorsMode(), QString("origami"));
        QCOMPARE(card.modes()->current(), QString("origami"));
        QVERIFY(card.swatches().contains("#ffb3ae"));

        // Everything, then off: Matugen is offered for removal.
        emit card.modes()->picked("everything");
        QCOMPARE(client.calls.last(), QString("setColorsMode everything "));
        emit card.modes()->picked("off");
        QVERIFY(card.asking().contains("Remove it too?"));
        emit card.yes()->clicked();
        QCOMPARE(client.calls.last(), QString("changePackages remove matugen"));
        QVERIFY(card.swatches().isEmpty());
        QVERIFY(said.isEmpty());
    }

    void anOmagamiSetupIsOfferedOnce() {
        QTemporaryDir dir;
        Settings s(dir.filePath("settings.json"));
        DemoOrigamiClient client;
        QWidget *home = Pages::home(&s, &client, [](const QString &) {});
        home->show();
        auto *go = home->findChild<PaperButton *>("bringOmagami");
        QVERIFY(go);
        QVERIFY(!go->isVisibleTo(home));
        client.setDemoOmagami(true);
        QVERIFY(go->isVisibleTo(home));
        emit go->clicked();
        QCOMPARE(client.calls.last(), QString("migrateOmagami"));
        QVERIFY(!go->isVisibleTo(home));
        delete home;
    }

    void someAppsStaySolid() {
        QTemporaryDir dir;
        Settings s(dir.filePath("settings.json"));
        QVERIFY(s.boolValue("glass.solidGames") && s.boolValue("glass.solidVideo"));
        DemoOrigamiClient client;
        SolidApps apps(&s, &client);
        QVERIFY(apps.apps().isEmpty());

        // From the apps open now, or typed; never twice, never odd names.
        const QString open = client.state().windows.first().appId;
        emit apps.open()->picked(open);
        apps.field()->setText("org.gimp.GIMP");
        emit apps.field()->returnPressed();
        apps.add(open);
        apps.add("bad\"name");
        QCOMPARE(apps.apps(), QStringList({open, "org.gimp.GIMP"}));
        QCOMPARE(s.text("glass.solid"), open + " org.gimp.GIMP");
        QVERIFY(!s.set("glass.solid", "ok $(x)"));

        emit apps.removeButton(open)->clicked();
        QCOMPARE(apps.apps(), QStringList({"org.gimp.GIMP"}));
        QVERIFY(!apps.removeButton(open));
    }

    void liquidSaysWhereItStandsAndRebuilds() {
        DemoOrigamiClient client;
        LiquidCard card(&client);
        QSignalSpy said(&card, &LiquidCard::said);
        card.show();
        QVERIFY(card.text().contains("ready"));
        QVERIFY(!card.rebuild()->isVisibleTo(&card));

        // Built for another Hyprland: paused, and a rebuild offered.
        client.setDemoLiquid("stale");
        QVERIFY(card.text().contains("0.56.1") && card.text().contains("bright frost"));
        QVERIFY(card.rebuild()->isVisibleTo(&card));
        client.liquidRebuildsAtOnce = false;
        emit card.rebuild()->clicked();
        QCOMPARE(client.calls.last(), QString("rebuildLiquid"));
        QVERIFY(card.text().contains("Rebuilding"));
        QVERIFY(!card.rebuild()->isVisibleTo(&card));
        client.liquidRebuildsAtOnce = true;
        client.setDemoLiquid("stale");
        emit card.rebuild()->clicked();
        QVERIFY(card.text().contains("ready"));
        QCOMPARE(said.last().first().toString(), QString("Origami Liquid is rebuilt for this Hyprland"));

        // Where it can't be built, it says what's missing instead.
        client.setDemoLiquid("missing", false);
        QVERIFY(card.text().contains("headers"));
        QVERIFY(!card.rebuild()->isVisibleTo(&card));
        // Hyprland updated but not restarted: log out first.
        client.setDemoLiquid("restart");
        QVERIFY(card.text().contains("Log out"));
    }

    void catalogThemesShowWhatTheyDoBeforeInstalling() {
        DemoOrigamiClient client;
        ThemeCatalog catalog(&client);
        QSignalSpy said(&catalog, &ThemeCatalog::said);
        catalog.resize(900, 900);
        catalog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&catalog));
        // Asked once it's looked at.
        QCOMPARE(client.calls.filter("searchCatalog").size(), 1);
        QCOMPARE(catalog.results()->tiles().size(), 6);
        QVERIFY(!catalog.detail()->isVisible());

        // One that runs scripts says so, beside the button that installs it.
        catalog.choose("ember-glow");
        QVERIFY(catalog.detail()->isVisible());
        QVERIFY(catalog.warnings().contains("install.sh"));
        emit catalog.install()->clicked();
        QCOMPARE(client.calls.last(), QString("installCatalogTheme ember-glow accepted"));
        QCOMPARE(said.last().first().toString(), QString("Installed Ember Glow and put it on"));
        QVERIFY(catalog.remove()->isVisible());
        emit catalog.remove()->clicked();
        QCOMPARE(client.calls.last(), QString("removeCatalogTheme ember-glow"));

        // One that only sets colours doesn't ask.
        catalog.choose("calm-sea");
        QVERIFY(catalog.warnings().isEmpty());
        QVERIFY(!catalog.remove()->isVisible());
        emit catalog.install()->clicked();
        QCOMPARE(client.calls.last(), QString("installCatalogTheme calm-sea"));

        // Colours narrow the list.
        emit catalog.hues()->picked("green");
        QCOMPARE(catalog.results()->tiles().size(), 1);
        QVERIFY(catalog.status().contains("1 theme"));
    }

    void flyoutLooksThenPutsOn() {
        DemoOrigamiClient client;
        FlyoutView view(&client);
        QSignalSpy done(&view, &FlyoutView::finished);
        view.resize(view.sizeHint());
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        view.open(FlyoutView::Themes);
        QVERIFY(view.items().size() > 2);
        QVERIFY(view.items().at(view.chosen()).current);
        const int start = view.chosen();

        // Looking changes nothing.
        QTest::keyClick(&view, start + 1 < view.items().size() ? Qt::Key_Right : Qt::Key_Left);
        QVERIFY(view.chosen() != start);
        QVERIFY(client.calls.filter("setTheme").isEmpty());
        const QString picked = view.items().at(view.chosen()).id;
        QTest::keyClick(&view, Qt::Key_Return);
        QCOMPARE(done.size(), 1);
        QVERIFY(client.calls.last().endsWith(picked));

        // Wallpapers: the downloaded ones.
        client.setWallpaper("demo10");
        client.setWallpaper("demo12");
        view.open(FlyoutView::Themes);
        QTest::keyClick(&view, Qt::Key_Tab);
        QCOMPARE(view.tab(), FlyoutView::Wallpapers);
        QCOMPARE(view.items().size(), 2);
        QVERIFY(view.items().at(view.chosen()).current);
        QTest::keyClick(&view, Qt::Key_Home);
        QTest::keyClick(&view, Qt::Key_Return);
        QVERIFY(client.calls.last().startsWith("useSavedWallpaper"));
        QTest::keyClick(&view, Qt::Key_Escape);
        QCOMPARE(done.size(), 3);
    }

    void displayDropdownMovesFollowingCardsTogether() {
        DemoOrigamiClient client;
        auto page = std::make_unique<QWidget>();
        auto *column = new QVBoxLayout(page.get());
        auto *manager = new DisplayManager(&client);
        auto *above = new QWidget;
        auto *below = new QWidget;
        above->setFixedHeight(48);
        below->setFixedHeight(120);
        column->addWidget(above);
        column->addWidget(manager);
        column->addWidget(below);
        column->addStretch();
        page->resize(1026, 1386);
        page->show();
        QVERIFY(QTest::qWaitForWindowExposed(page.get()));
        QTest::qWait(30);
        const QRect before(above->mapTo(page.get(), QPoint()), above->size());
        const QRect after = below->geometry();
        const int closed = manager->height();
        m_settings->set("interface.motion", "full");
        for (bool open : {true, false}) {
            int previous = manager->height();
            manager->setOpen(open);
            for (int frame = 0; frame < 40; ++frame) {
                QTest::qWait(15);
                QCOMPARE(QRect(above->mapTo(page.get(), QPoint()), above->size()), before);
                QCOMPARE(below->geometry(), after.translated(0, manager->height() - closed));
                QVERIFY(open ? manager->height() >= previous : manager->height() <= previous);
                previous = manager->height();
            }
            if (open)
                QTRY_VERIFY(manager->height() > closed);
            else
                QTRY_COMPARE(manager->height(), closed);
            QCOMPARE(QRect(above->mapTo(page.get(), QPoint()), above->size()), before);
            QCOMPARE(below->geometry(), after.translated(0, manager->height() - closed));
        }
        m_settings->set("interface.motion", "off");
    }

    void displayDropdownKeepsControlsStable() {
        DemoOrigamiClient client;
        DisplayManager manager(&client);
        manager.resize(800, 700);
        manager.show();
        QVERIFY(QTest::qWaitForWindowExposed(&manager));
        manager.setOpen(true);
        QTRY_VERIFY(manager.arranger()->isVisible());
        QCoreApplication::processEvents();
        const QRect preview = manager.arranger()->geometry();
        const QRect rotation = manager.rotations()->geometry();
        m_settings->set("interface.motion", "full");
        manager.setOpen(false);
        QTRY_VERIFY(manager.rotations()->visibleRegion().isEmpty());
        QVERIFY(manager.arranger()->isVisible());
        QCOMPARE(manager.arranger()->geometry(), preview);
        QCOMPARE(manager.rotations()->geometry(), rotation);
        manager.setOpen(true);
        QTRY_VERIFY(!manager.rotations()->visibleRegion().isEmpty());
        QCOMPARE(manager.arranger()->geometry(), preview);
        QCOMPARE(manager.rotations()->geometry(), rotation);
        manager.setOpen(false);
        QTRY_VERIFY(!manager.arranger()->isVisible());
        m_settings->set("interface.motion", "off");
    }

    void displayChangesAskToBeKept() {
        DemoOrigamiClient client;
        DisplayManager manager(&client);
        manager.resize(800, 700);
        manager.show();
        QVERIFY(QTest::qWaitForWindowExposed(&manager));
        QVERIFY(!manager.isOpen());
        QTest::keyClick(manager.header(), Qt::Key_Space);
        QVERIFY(manager.isOpen());
        QCOMPARE(manager.arranger()->selected(), QString("DP-1"));

        // A new mode goes through and waits to be kept; left alone it goes back.
        manager.modes()->setFocus();
        QTest::keyClick(manager.modes(), Qt::Key_Down);
        QCOMPARE(client.calls.last(), QString("setDisplay DP-1 mode 2560x1440@60.00Hz"));
        QCOMPARE(client.displays().first().refresh, 60.0);
        QCOMPARE(manager.countdown(), 12);
        QSignalSpy said(&manager, &DisplayManager::said);
        manager.goBack();
        QCOMPARE(client.calls.last(), QString("setDisplay DP-1 mode 2560x1440@143.99Hz"));
        QCOMPARE(manager.countdown(), 0);
        QCOMPARE(said.last().first().toString(), QString("Display settings put back"));

        // Kept, it stays.
        manager.scales()->setFocus();
        QTest::keyClick(manager.scales(), Qt::Key_Right);
        QCOMPARE(client.calls.last(), QString("setDisplay DP-1 scale 1.25"));
        manager.keep();
        QCOMPARE(client.displays().first().scale, 1.25);
        QCOMPARE(said.last().first().toString(), QString("Display settings kept"));

        // Another display picked with the arrows; turned a quarter.
        manager.arranger()->setFocus();
        QTest::keyClick(manager.arranger(), Qt::Key_Right);
        QCOMPARE(manager.arranger()->selected(), QString("HDMI-A-1"));
        QTest::mouseClick(manager.rotations(), Qt::LeftButton, {}, manager.rotations()->chipRect(1).center().toPoint());
        QCOMPARE(client.calls.last(), QString("setDisplay HDMI-A-1 rotation 90"));
        manager.keep();

        // Dragging a display across arranges them, snapped.
        const QRectF hdmi = manager.arranger()->tileRect("HDMI-A-1");
        const QRectF dp = manager.arranger()->tileRect("DP-1");
        QTest::mousePress(manager.arranger(), Qt::LeftButton, {}, hdmi.center().toPoint());
        QMouseEvent move(QEvent::MouseMove, QPointF(dp.left() - hdmi.width() / 2 - 30, hdmi.center().y()),
                         manager.arranger()->mapToGlobal(QPointF(0, 0)), Qt::NoButton, Qt::LeftButton, {});
        QApplication::sendEvent(manager.arranger(), &move);
        QTest::mouseRelease(manager.arranger(), Qt::LeftButton, {}, move.position().toPoint());
        QVERIFY2(client.calls.last().startsWith("arrangeDisplays DP-1=1080x"), qPrintable(client.calls.last()));
        QVERIFY2(client.calls.last().contains(" HDMI-A-1=0x"), qPrintable(client.calls.last()));
        QCOMPARE(manager.countdown(), 12);
        manager.goBack();
        QCOMPARE(client.calls.last(), QString("arrangeDisplays DP-1=0x0 HDMI-A-1=2560x180"));
    }

    void disabledRemovalOnlyAppearsUnderAdvanced() {
        DisabledDialog dialog;
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto *tabs = dialog.findChild<ChipRow *>("disabledTabs");
        auto *remove = dialog.findChild<PaperButton *>("removeOrigami");
        auto *enable = dialog.findChild<PaperButton *>("enableOrigami");
        QVERIFY(tabs && remove && enable);
        QVERIFY(!remove->isVisible() && enable->isVisible());
        QTest::mouseClick(tabs, Qt::LeftButton, {}, tabs->chipRect(1).center().toPoint());
        QVERIFY(remove->isVisible() && !enable->isVisible());
        QTest::mouseClick(tabs, Qt::LeftButton, {}, tabs->chipRect(0).center().toPoint());
        QVERIFY(!remove->isVisible() && enable->isVisible());
    }

    void homeTilesSayHowThingsAreAndGoThere() {
        DemoOrigamiClient client;
        QuickTiles tiles(&client);
        tiles.resize(900, tiles.heightForWidth(900));
        tiles.show();
        QVERIFY(QTest::qWaitForWindowExposed(&tiles));
        QCOMPARE(tiles.ids(), QStringList({"themes", "spotlight", "displays"}));
        QCOMPARE(tiles.state("themes"), QString("7 themes"));
        QCOMPARE(tiles.tileRect(2).top(), tiles.tileRect(0).top());
        QSignalSpy chosen(&tiles, &QuickTiles::chosen);
        QTest::mouseClick(&tiles, Qt::LeftButton, {}, tiles.tileRect(2).center().toPoint());
        QCOMPARE(chosen.last().first().toString(), QString("displays"));
        tiles.setFocus();
        QTest::keyClick(&tiles, Qt::Key_Right);
        QTest::keyClick(&tiles, Qt::Key_Return);
        QCOMPARE(chosen.last().first().toString(), QString("spotlight"));
    }

    void spotlightMatchesLikeAPerson() {
        QCOMPARE(Search::match("firefox", "Firefox"), 100.0);
        QVERIFY(Search::match("fire", "Firefox") > Search::match("fox", "Firefox"));
        QVERIFY(Search::match("fox", "Fire Fox") > Search::match("ref", "Firefox"));
        QVERIFY(Search::match("vsc", "Visual Studio Code") > 0);
        QVERIFY(Search::match("ffx", "Firefox") > 0);
        QVERIFY(Search::match("files work", "Files at work") > 0);
        // Letters scattered across words don't count.
        QCOMPARE(Search::match("fire", "Fedora Media Writer"), 0.0);
        QCOMPARE(Search::match("zz", "Firefox"), 0.0);
    }

    void spotlightAnswersSums() {
        double v = 0;
        QVERIFY(Search::calculate("12*(3+4)/2", &v));
        QCOMPARE(v, 42.0);
        QVERIFY(Search::calculate("2^10", &v));
        QCOMPARE(v, 1024.0);
        QVERIFY(Search::calculate("50% * 8", &v));
        QCOMPARE(v, 4.0);
        QVERIFY(Search::calculate("-3 + 5", &v));
        QCOMPARE(v, 2.0);
        QVERIFY(!Search::calculate("1/0", &v));
        QVERIFY(!Search::calculate("42", &v));
        QVERIFY(!Search::calculate("firefox", &v));
        QVERIFY(!Search::calculate("2 +", &v));
    }

    void spotlightReadsAppsAndCommands() {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("apps/sub"));
        QDir().mkpath(dir.filePath("bin"));
        write(dir.filePath("apps/paper.desktop"),
              "[Desktop Entry]\nType=Application\nName=Paper\nComment=Fold things\nExec=paper --new %U\nIcon=paper\n"
              "[Desktop Action x]\nName=Not this\n");
        write(dir.filePath("apps/sub/inked.desktop"), "[Desktop Entry]\nType=Application\nName=Inked\nExec=inked\nTerminal=true\n");
        write(dir.filePath("apps/hidden.desktop"), "[Desktop Entry]\nType=Application\nName=Hidden\nExec=x\nNoDisplay=true\n");
        write(dir.filePath("apps/link.desktop"), "[Desktop Entry]\nType=Link\nName=Link\nURL=x\n");
        write(dir.filePath("bin/omarchy-paper-fold"), "#!/bin/bash\n# omarchy:summary=Fold the paper\n# omarchy:args=[-y]\n");
        write(dir.filePath("bin/omarchy-paper-cut"), "#!/bin/bash\n# omarchy:summary=Cut the paper\n# omarchy:args=<width>\n");
        write(dir.filePath("bin/omarchy-paper-glue"), "#!/bin/bash\n# omarchy:summary=Glue\n# omarchy:hidden=true\n");
        write(dir.filePath("bin/omarchy-paper-press"), "#!/bin/bash\n# omarchy:summary=Press it\n# omarchy:requires-sudo=true\n");
        Catalog catalog({dir.filePath("apps")}, dir.filePath("bin"));
        QStringList apps;
        for (const Hit &h : catalog.apps())
            apps << h.id;
        apps.sort();
        QCOMPARE(apps, QStringList({"paper.desktop", "sub-inked.desktop"}));
        for (const Hit &h : catalog.apps()) {
            if (h.id == "paper.desktop") {
                QCOMPARE(h.title, QString("Paper"));
                QCOMPARE(h.command, QStringList({"paper", "--new"}));
                QCOMPARE(h.icon, QString("paper"));
            } else {
                QVERIFY(h.terminal);
            }
        }
        QStringList commands;
        for (const Hit &h : catalog.commands())
            commands << h.id;
        commands.sort();
        QCOMPARE(commands, QStringList({"omarchy-paper-fold", "omarchy-paper-press"}));
        for (const Hit &h : catalog.commands())
            QCOMPARE(h.terminal, h.id == "omarchy-paper-press");
    }

    void spotlightPrefixesAndHistory() {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("apps"));
        QDir().mkpath(dir.filePath("bin"));
        write(dir.filePath("apps/a.desktop"), "[Desktop Entry]\nType=Application\nName=Paper Cutter\nExec=a\n");
        write(dir.filePath("apps/b.desktop"), "[Desktop Entry]\nType=Application\nName=Paper Folder\nExec=b\n");
        write(dir.filePath("bin/omarchy-paper"), "#!/bin/bash\n# omarchy:summary=Paper from Omarchy\n");
        Catalog catalog({dir.filePath("apps")}, dir.filePath("bin"));
        Settings settings(dir.filePath("settings.json"));
        DemoOrigamiClient client;
        Search search(&catalog, &client, &settings, dir.filePath("history.json"));

        // Unprefixed: apps and pages, never Omarchy's commands.
        auto kinds = [&](const QString &q) {
            QSet<int> k;
            for (const Hit &h : search.find(q))
                k << h.kind;
            return k;
        };
        QVERIFY(kinds("paper").contains(Hit::App));
        QVERIFY(!kinds("paper").contains(Hit::Command));
        QCOMPARE(kinds(">paper"), QSet<int>({Hit::Command}));
        QCOMPARE(kinds("=2+2"), QSet<int>({Hit::Calc}));
        QCOMPARE(search.find("2+2").first().kind, Hit::Calc);
        QCOMPARE(kinds("#ember"), QSet<int>({Hit::Theme}));
        QCOMPARE(kinds("!terminal"), QSet<int>({Hit::Window}));
        QCOMPARE(search.find("bar").first().kind, Hit::Page);

        // A prefix can be any one symbol, but not a letter, a space or another's.
        QVERIFY(settings.set("spotlight.prefix.commands", "/"));
        QCOMPARE(kinds("/paper"), QSet<int>({Hit::Command}));
        QVERIFY(!settings.set("spotlight.prefix.files", "/"));
        QVERIFY(!settings.set("spotlight.prefix.files", "a"));
        QVERIFY(!settings.set("spotlight.prefix.files", " "));
        QVERIFY(!settings.set("spotlight.prefix.files", "@@"));
        QCOMPARE(settings.text("spotlight.prefix.files"), QString("@"));

        // What's chosen rises, and is remembered.
        const QList<Hit> before = search.find("paper");
        QVERIFY(before.size() >= 2);
        const Hit later = before[1];
        search.chosen(later);
        QCOMPARE(search.find("paper").first().title, later.title);
        Search again(&catalog, &client, &settings, dir.filePath("history.json"));
        QCOMPARE(again.find("paper").first().title, later.title);
        QCOMPARE(again.find("").first().title, later.title);
    }

    void localChatSetupAndFollowUp() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        LocalChat chat(nullptr, server.serverPort());
        auto models = chat.findChild<QComboBox *>();
        auto transcript = chat.findChild<QTextEdit *>();
        auto respond = [&](QByteArray path, QByteArray body, QByteArray expected = {}) {
            QTRY_VERIFY(server.hasPendingConnections());
            auto socket = server.nextPendingConnection();
            QTRY_VERIFY(socket->peek(socket->bytesAvailable()).contains("\r\n\r\n"));
            QTRY_VERIFY(socket->peek(socket->bytesAvailable()).contains(expected));
            QVERIFY(socket->readAll().contains("/api/" + path + " "));
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) +
                          "\r\n\r\n" + body);
            socket->disconnectFromHost();
        };
        chat.discover();
        respond("tags", R"({"models":[{"name":"remote:cloud"}]})");
        QTRY_VERIFY(models->isEnabled());
        QCOMPARE(models->count(), 0);
        auto buttons = chat.findChildren<QPushButton *>();
        for (auto button : buttons)
            if (button->text() == "Download model")
                button->click();
        respond("pull", "{\"status\":\"success\"}\n", "qwen2.5:1.5b");
        respond("tags", R"({"models":[{"name":"local:small"}]})");
        QTRY_COMPARE(models->currentText(), "local:small");
        chat.submit("hello");
        respond("chat", R"({"message":{"content":"Hi"}}
{"message":{"content":" there"},"done":true}
)", "hello");
        QTRY_VERIFY(transcript->toPlainText().contains("Hi there"));
        QTRY_VERIFY(models->isEnabled());
        chat.submit("again");
        respond("chat", "{\"message\":{\"content\":\"ok\"},\"done\":true}\n", "Hi there");
        QTRY_VERIFY(transcript->toPlainText().endsWith("ok"));
    }

    void spotlightPanelAnswersTheKeyboard() {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("apps"));
        write(dir.filePath("apps/a.desktop"), "[Desktop Entry]\nType=Application\nName=Zebra Cutter\nExec=a\n");
        write(dir.filePath("apps/b.desktop"), "[Desktop Entry]\nType=Application\nName=Zebra Folder\nExec=b\n");
        Catalog catalog({dir.filePath("apps")}, dir.filePath("bin"));
        Settings settings(dir.filePath("settings.json"));
        DemoOrigamiClient client;
        Search search(&catalog, &client, &settings, dir.filePath("history.json"));
        FakeRunner runner;
        SpotlightView view(&search, &client, &runner);
        view.resize(view.sizeHint());
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QSignalSpy finished(&view, &SpotlightView::finished);

        view.open("ai hello");
        auto chat = view.findChild<LocalChat *>();
        QVERIFY(chat && chat->isVisible());
        QVERIFY(view.hits().isEmpty());
        QTest::keyClick(view.field(), Qt::Key_Escape);
        QVERIFY(chat->isHidden());
        QVERIFY(view.field()->text().isEmpty());
        QCOMPARE(finished.count(), 0);
        QTest::keyClicks(view.field(), "zebra");
        QCOMPARE(view.hits().size(), 2);
        QTest::keyClick(view.field(), Qt::Key_Down);
        QCOMPARE(view.current(), 1);
        const QString second = view.hits()[1].title;
        QTest::keyClick(view.field(), Qt::Key_Return);
        QCOMPARE(runner.ran.size(), 1);
        QCOMPARE(runner.ran[0].title, second);
        QCOMPARE(finished.size(), 1);

        // Tab steps through the prefixes, keeping what's typed.
        view.open("zebra");
        QTest::keyClick(view.field(), Qt::Key_Tab);
        QCOMPARE(view.field()->text(), QString(">zebra"));
        QTest::keyClick(view.field(), Qt::Key_Tab);
        QCOMPARE(view.field()->text(), QString("@zebra"));
        QTest::keyClick(view.field(), Qt::Key_Backtab);
        QTest::keyClick(view.field(), Qt::Key_Backtab);
        QCOMPARE(view.field()->text(), QString("zebra"));

        // Ctrl+2 runs the second row; a click on the kind pill moves to the next kind.
        QTest::keyClick(view.field(), Qt::Key_2, Qt::ControlModifier);
        QCOMPARE(runner.ran.size(), 2);
        view.open("zebra");
        QTest::mouseClick(&view, Qt::LeftButton, {}, view.filterRect().center().toPoint());
        QCOMPARE(view.field()->text(), QString(">zebra"));
        view.field()->setText("zebra");

        // Esc clears, then closes.
        QTest::keyClick(view.field(), Qt::Key_Escape);
        QCOMPARE(view.field()->text(), QString());
        QCOMPARE(finished.size(), 2);
        QTest::keyClick(view.field(), Qt::Key_Escape);
        QCOMPARE(finished.size(), 3);

        // A click on a row runs it.
        view.open("zebra");
        QTest::mouseClick(&view, Qt::LeftButton, {}, view.rowRect(0).center().toPoint());
        QCOMPARE(runner.ran.size(), 3);
    }

    void spotlightHasSectionsAndActions() {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("apps"));
        write(dir.filePath("apps/a.desktop"), "[Desktop Entry]\nType=Application\nName=Zebra Cutter\nExec=a\n");
        Catalog catalog({dir.filePath("apps")}, dir.filePath("bin"));
        Settings settings(dir.filePath("settings.json"));
        DemoOrigamiClient client;
        Search search(&catalog, &client, &settings, dir.filePath("history.json"));
        FakeRunner runner;
        SpotlightView view(&search, &client, &runner);
        view.resize(view.sizeHint());
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        const QSize size = view.size();

        // Nothing typed: Origami's pages, and no suggestions yet.
        view.open();
        QCOMPARE(view.sections(), QStringList({"Origami"}));
        // A sum comes first, as its own card; the panel keeps its size.
        view.open("2+2");
        QCOMPARE(view.sections().first(), QString("Calculator"));
        QCOMPARE(view.hits().first().title, QString("4"));
        QCOMPARE(view.sizeHint(), size);

        // Ctrl + K opens the actions; Enter runs one; Esc only closes them.
        view.open("zebra");
        QCOMPARE(view.sections(), QStringList({"Results"}));
        QTest::keyClick(view.field(), Qt::Key_K, Qt::ControlModifier);
        QVERIFY(view.actionsOpen());
        QCOMPARE(view.shownActions().first().label, QString("Open app"));
        QTest::keyClick(view.field(), Qt::Key_Escape);
        QVERIFY(!view.actionsOpen());
        QCOMPARE(view.field()->text(), QString("zebra"));
        // Typing narrows them, without touching the search.
        QTest::keyClick(view.field(), Qt::Key_K, Qt::ControlModifier);
        QTest::keyClicks(view.field(), "copy");
        QCOMPARE(view.shownActions().size(), 1);
        QCOMPARE(view.field()->text(), QString("zebra"));
        QTest::keyClick(view.field(), Qt::Key_Return);
        QCOMPARE(runner.acted, QStringList({"copy-title Zebra Cutter"}));

        // Ctrl + Enter runs the second action straight away.
        view.open("zebra");
        QTest::keyClick(view.field(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(runner.acted.size(), 2);

        // Once chosen it's a suggestion, and an action takes it out again.
        view.open("zebra");
        QTest::keyClick(view.field(), Qt::Key_Return);
        view.open();
        QCOMPARE(view.sections(), QStringList({"Suggestions", "Origami"}));
        QTest::keyClick(view.field(), Qt::Key_K, Qt::ControlModifier);
        QCOMPARE(view.shownActions().last().id, QString("forget"));
        view.runAction(int(view.shownActions().size()) - 1);
        QCOMPARE(view.sections(), QStringList({"Origami"}));
    }

    void prefixKeysTakeASymbol() {
        QTemporaryDir dir;
        Settings settings(dir.filePath("settings.json"));
        PrefixKeys keys(&settings, {{"spotlight.prefix.commands", "Omarchy"}, {"spotlight.prefix.files", "Files"}});
        keys.resize(400, 130);
        keys.show();
        QVERIFY(QTest::qWaitForWindowExposed(&keys));
        QTest::mouseClick(&keys, Qt::LeftButton, {}, keys.capRect(0).center().toPoint());
        QCOMPARE(keys.listening(), 0);
        // A letter, or the other key's symbol, is refused and it keeps listening.
        QTest::keyClick(&keys, Qt::Key_A);
        QTest::keyClicks(&keys, "@");
        QCOMPARE(keys.listening(), 0);
        QCOMPARE(settings.text("spotlight.prefix.commands"), QString(">"));
        QTest::keyClicks(&keys, "/");
        QCOMPARE(keys.listening(), -1);
        QCOMPARE(settings.text("spotlight.prefix.commands"), QString("/"));
        // Esc leaves a key as it was.
        QTest::mouseClick(&keys, Qt::LeftButton, {}, keys.capRect(1).center().toPoint());
        QTest::keyClick(&keys, Qt::Key_Escape);
        QCOMPARE(keys.listening(), -1);
        QCOMPARE(settings.text("spotlight.prefix.files"), QString("@"));
        // Undo puts the symbol back.
        QCOMPARE(settings.undo(), QString("spotlight.prefix.commands"));
        QCOMPARE(settings.text("spotlight.prefix.commands"), QString(">"));
    }

    void shortcutsPageCapturesResolvesConflictsAndResets() {
        QCOMPARE(ShortcutsView::formatKeys("SUPER + SHIFT + RETURN"), QString("Super + Shift + Enter"));
        QCOMPARE(ShortcutsView::formatKeys("SUPER + Super_L"), QString("Super (tap)"));
        QCOMPARE(ShortcutsView::comboFromKey(Qt::Key_P, Qt::MetaModifier | Qt::ShiftModifier, 0),
                 QString("SUPER + SHIFT + P"));
        bool needsMod = false;
        QCOMPARE(ShortcutsView::comboFromKey(Qt::Key_A, Qt::NoModifier, 0, false, nullptr, &needsMod), QString());
        QVERIFY(needsMod);

        DemoOrigamiClient client;
        ShortcutsView view(&client);
        view.resize(800, 600);
        view.show();

        // Capture a free shortcut on origami:flyout (SUPER + ALT + P).
        view.startCapture("origami:flyout");
        QCOMPARE(view.capturingId(), QString("origami:flyout"));
        QVERIFY(client.calls.contains("captureShortcuts on"));
        QTest::keyClick(&view, Qt::Key_P, Qt::MetaModifier | Qt::AltModifier);
        QVERIFY(view.capturingId().isEmpty());
        QVERIFY(client.calls.contains("captureShortcuts off"));
        QVERIFY(client.calls.contains("applyShortcut origami:flyout=SUPER + ALT + P"));

        // Capture a conflicting shortcut (SUPER + W, owned by Close window) -> conflict banner.
        view.startCapture("origami:flyout");
        QTest::keyClick(&view, Qt::Key_W, Qt::MetaModifier);
        QCOMPARE(view.conflictId(), QString("SUPER + W"));

        // Backspace unbinds a shortcut cleanly.
        view.startCapture("origami:snap");
        QTest::keyClick(&view, Qt::Key_Backspace);
        QVERIFY(client.calls.contains("applyShortcut origami:snap="));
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
            QCOMPARE(window.pageId(2), QString("wallpapers"));
            QTest::keyClick(&window, Qt::Key_PageDown, Qt::ControlModifier);
            QCOMPARE(window.page(), 3);
            QCOMPARE(window.pageId(3), QString("glass"));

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

            for (const auto &tab : {"browse", "studio", "schedule", "themes"}) {
                window.ShowPage(tab);
                QCOMPARE(window.pageId(window.page()), QString("appearance"));
                QCOMPARE(window.currentTab(), QString(tab));
            }
            for (const auto &tab : {"glass", "colours", "lock"}) {
                window.ShowPage(tab);
                QCOMPARE(window.pageId(window.page()), QString(tab));
                QCOMPARE(window.currentTab(), QString(tab));
            }

            // The bar switch adds the module,
            // and saved settings ask origamid to bring modules in line.
            window.ShowPage("bar");
            QCOMPARE(window.pageId(window.page()), QString("bar"));
            QCOMPARE(window.currentTab(), QString("bar"));
            auto *barPane = Pages::activeTabWidget(window.pages()->page(window.page()));
            QVERIFY(barPane);
            auto *barSwitch = barPane->findChild<FoldRow *>();
            QVERIFY(barSwitch);
            QVERIFY(barSwitch->isEnabled());
            barSwitch->fold()->flip();
            QCOMPARE(client.calls.last(), QString("setModule origami.bar on"));
            QVERIFY(client.module("origami.bar").enabled);
            QCOMPARE(window.toast()->text(), QString("Origami bar is on"));
            settings.set("bar.autohide", true);
            QVERIFY(settings.flush());
            QCOMPARE(client.calls.last(), QString("syncModules"));

            // Ctrl+K opens Spotlight over the app; a page result turns to the
            // right category and sub-tab.
            QTemporaryDir apps;
            Catalog catalog({apps.path()}, apps.path());
            Search search(&catalog, &client, &settings, apps.filePath("history.json"));
            window.setSearch(&search);
            QTest::keyClick(&window, Qt::Key_K, Qt::ControlModifier);
            QVERIFY(window.spotlight()->isOpen());
            // Esc inside Spotlight must dismiss Spotlight, not be eaten by MainWindow's help shortcut.
            QTest::keyClick(window.spotlight()->view()->field(), Qt::Key_Escape);
            QVERIFY(!window.spotlight()->isOpen());
            QTest::keyClick(&window, Qt::Key_K, Qt::ControlModifier);
            QVERIFY(window.spotlight()->isOpen());
            QTest::keyClicks(window.spotlight()->view()->field(), "glass");
            QCOMPARE(window.spotlight()->view()->hits().first().kind, Hit::Page);
            QTest::keyClick(window.spotlight()->view()->field(), Qt::Key_Return);
            QVERIFY(!window.spotlight()->isOpen());
            QCOMPARE(window.pageId(window.page()), QString("glass"));
            QCOMPARE(window.currentTab(), QString("glass"));
            // motion.pauseFor persists and Settings::reload() picks up external edits.
            QVERIFY(settings.set("motion.pauseFor", "mpv obs"));
            QCOMPARE(settings.text("motion.pauseFor"), QString("mpv obs"));
            QVERIFY(settings.flush());
            {
                QFile f(settings.path());
                QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
                f.write(R"({"motion.pauseFor":"vlc","frames.gapsIn":12})");
            }
            settings.reload();
            QCOMPARE(settings.text("motion.pauseFor"), QString("vlc"));
            QCOMPARE(settings.intValue("frames.gapsIn"), 12);
            window.ShowPage("spotlight");
            QCOMPARE(window.pageId(window.page()), QString("spotlight"));
            QCOMPARE(window.currentTab(), QString("spotlight"));
            auto *spotSwitch = Pages::activeTabWidget(window.pages()->page(window.page()))->findChild<FoldRow *>();
            QVERIFY(spotSwitch);
            spotSwitch->fold()->flip();
            QCOMPARE(client.calls.last(), QString("setModule origami.spotlight on"));
            window.ShowPage("shortcuts");
            QCOMPARE(window.pageId(window.page()), QString("shortcuts"));
            QCOMPARE(window.currentTab(), QString("shortcuts"));

            window.ShowPage("glass");
            auto *glassPage = Pages::activeTabWidget(window.pages()->page(window.page()));
            auto *blur = glassPage->findChild<QSlider *>("glass.blur");
            auto *bend = glassPage->findChild<QSlider *>("glass.refraction");
            auto *shine = glassPage->findChild<QSlider *>("glass.highlights");
            QVERIFY(blur && bend && shine);
            settings.set("glass.style", "clear");
            QVERIFY(!blur->isVisible() && !bend->isVisible());
            settings.set("glass.style", "liquid");
            QVERIFY(blur->isVisible() && bend->isVisible() && shine->isVisible());
            const QSize previousSize = window.size();
            for (const QSize size : {QSize(940, 620), QSize(1258, 1387)}) {
                window.resize(size);
                QCoreApplication::processEvents();
                auto *styles = glassPage->findChild<ChipRow *>("glassStyle");
                auto *presets = glassPage->findChild<ChipRow *>("glassPresets");
                QVERIFY(styles && presets);
                for (auto *row : {styles, presets}) {
                    QVERIFY(row->height() >= row->sizeHint().height());
                    QVERIFY(QRectF(row->rect()).contains(row->chipRect(2)));
                }
                QVERIFY(styles->mapTo(glassPage, styles->rect().bottomLeft()).y() < presets->mapTo(glassPage, QPoint()).y());
            }
            window.resize(previousSize);
            settings.set("glass.enabled", true);
            QSignalSpy saves(&settings, &Settings::saved);
            QSignalSpy restyles(&Style::get(), &Style::changed);
            bend->setSliderDown(true);
            bend->setValue(21);
            bend->setValue(22);
            QCOMPARE(saves.count(), 0);
            QTRY_VERIFY_WITH_TIMEOUT(client.calls.contains("previewGlass glass.refraction 22"), 500);
            bend->setValue(23);
            bend->setSliderDown(false);
            QCOMPARE(saves.count(), 1);
            QVERIFY(client.calls.contains("previewGlass glass.refraction 23"));
            QCOMPARE(restyles.count(), 0);
            bend->setValue(37);
            QCOMPARE(settings.intValue("glass.refraction"), 37);
            settings.set("glass.highlights", 12);
            QCOMPARE(shine->value(), 12);

            // Frames and Glass each turn their module on from the top of their tab.
            for (const QString &id : {QStringLiteral("frames"), QStringLiteral("glass")}) {
                window.ShowPage(id);
                auto *row = Pages::activeTabWidget(window.pages()->page(window.page()))->findChild<FoldRow *>();
                QVERIFY(row);
                QVERIFY(row->isEnabled());
                row->fold()->flip();
                QCOMPARE(client.calls.last(), QString("setModule origami.%1 on").arg(id));
            }

            // Preferences, Desktop Shells, and Lock & Login deep-link cleanly.
            window.ShowPage("advanced");
            QCOMPARE(window.pageId(window.page()), QString("general"));
            QCOMPARE(window.currentTab(), QString("advanced"));
            QVERIFY(!window.findChild<PaperButton *>("removeOrigami"));
            window.ShowPage("profiles");
            QCOMPARE(window.pageId(window.page()), QString("profiles"));
            QCOMPARE(window.currentTab(), QString("profiles"));
            window.ShowPage("shells");
            QCOMPARE(window.pageId(window.page()), QString("shells"));
            QCOMPARE(window.currentTab(), QString("shells"));
            window.ShowPage("interface");
            QCOMPARE(window.pageId(window.page()), QString("general"));
            QCOMPARE(window.currentTab(), QString("preferences"));
            window.ShowPage("lock");
            QCOMPARE(window.pageId(window.page()), QString("lock"));
            QCOMPARE(window.currentTab(), QString("lock"));
            QVERIFY(window.pageCount() >= 15);
            QVERIFY(window.pages()->page(0)->findChild<UptimeClock *>());
            QVERIFY(window.pages()->page(0)->findChild<ThemeNow *>());
            QVERIFY(!window.findChild<QLineEdit *>("settingsSearch"));
            QVERIFY(window.ToggleSpotlight());
            QVERIFY(window.spotlight()->isOpen());
            QVERIFY(window.ToggleSpotlight());
            auto *field = window.spotlight()->view()->field();
            for (const auto &[query, destination] : QList<QPair<QString, QString>>{
                     {"blur", "glass"}, {"gaps", "frames"}, {"keyboard", "shortcuts"},
                     {"island", "bar"}, {"monitor", "displays"}}) {
                QTest::keyClick(&window, Qt::Key_F, Qt::ControlModifier);
                QVERIFY(field->hasFocus());
                QTest::keyClicks(field, query);
                QTest::keyClick(field, Qt::Key_Return);
                QCOMPARE(window.pageId(window.page()), destination);
            }
            QTest::keyClick(&window, Qt::Key_Left, Qt::AltModifier);
            QCOMPARE(window.pageId(window.page()), "bar");
            QTest::keyClick(&window, Qt::Key_Right, Qt::AltModifier);
            QCOMPARE(window.pageId(window.page()), "displays");
            QTest::mouseClick(field, Qt::BackButton);
            QCOMPARE(window.pageId(window.page()), "bar");
            QTest::mouseClick(field, Qt::ForwardButton);
            QCOMPARE(window.pageId(window.page()), "displays");
            auto *displays = window.pages()->page(window.page())->findChild<DisplayManager *>();
            QVERIFY(displays);
            QVERIFY(displays->isOpen());

            window.ShowPage("home");
            auto *preview = window.findChild<QWidget *>("desktopPreview");
            QVERIFY(preview);
            const int mid = preview->width() / 2;
            const int row = preview->height() - 31;
            const auto snapshot = [preview](QPoint point) {
                QTest::mouseMove(preview, point);
                return preview->grab().toImage();
            };
            const auto idle = snapshot({mid, 120});
            for (QPoint point : {QPoint(mid, 26), QPoint(mid / 2, 120),
                                 QPoint(mid + mid / 2, 120), QPoint(mid - 110, row),
                                 QPoint(mid + 78, row)}) {
                QVERIFY(snapshot(point) != idle);
                QCOMPARE(snapshot({mid, 120}), idle);
            }
            QCOMPARE(snapshot({mid - 189, row - 16}), idle);
            QTest::mouseClick(preview, Qt::LeftButton, {}, QPoint(preview->width()/4, 120));
            QCOMPARE(window.pageId(window.page()), "glass");
            auto *glassRoot = window.pages()->page(window.page());
            auto *tabs = glassRoot->findChild<ChipRow *>("categoryTabs");
            auto *scroll = glassRoot->findChild<QScrollArea *>();
            QVERIFY(tabs && scroll);
            const auto pinned = tabs->mapTo(&window, QPoint());
            auto *offset = scroll->verticalScrollBar();
            offset->setValue(100);
            QVERIFY(offset->value() > 0);
            const int saved = offset->value();
            QCOMPARE(tabs->mapTo(&window, QPoint()), pinned);
            window.ShowPage("exceptions");
            QTest::keyClick(&window, Qt::Key_Left, Qt::AltModifier);
            QCOMPARE(window.currentTab(), "glass");
            QTRY_COMPARE(offset->value(), saved);
            window.ShowPage("bar.clock24h");
            QCOMPARE(window.currentTab(), "widgets");
            window.ShowPage("desktop");
            QCOMPARE(window.currentTab(), "frames");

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

    void packageManagerArgsMatchDistro() {
        const QStringList pkgs = {QStringLiteral("matugen")};
        const QStringList allTools = {QStringLiteral("pacman"), QStringLiteral("dnf"),
                                      QStringLiteral("apt-get"), QStringLiteral("zypper")};

        QCOMPARE(OrigamiClient::packageManagerArgs(pkgs, true, QStringLiteral("ID=omarchy\nID_LIKE=arch\n"), allTools),
                 QStringList({"--", "sudo", "pacman", "-S", "--needed", "--asdeps", "--", "matugen"}));
        QCOMPARE(OrigamiClient::packageManagerArgs(pkgs, false, QStringLiteral("ID=arch\n"), allTools),
                 QStringList({"--", "sudo", "pacman", "-Rns", "--", "matugen"}));

        QCOMPARE(OrigamiClient::packageManagerArgs(pkgs, true, QStringLiteral("ID=fedora\n"), allTools),
                 QStringList({"--", "sudo", "dnf", "install", "--", "matugen"}));
        QCOMPARE(OrigamiClient::packageManagerArgs(pkgs, false, QStringLiteral("ID=fedora\n"), allTools),
                 QStringList({"--", "sudo", "dnf", "remove", "--", "matugen"}));

        QCOMPARE(OrigamiClient::packageManagerArgs(pkgs, true, QStringLiteral("ID=ubuntu\nID_LIKE=debian\n"), allTools),
                 QStringList({"--", "sudo", "apt-get", "install", "--mark-auto", "--", "matugen"}));
        QCOMPARE(OrigamiClient::packageManagerArgs(pkgs, false, QStringLiteral("ID=debian\n"), allTools),
                 QStringList({"--", "sudo", "apt-get", "remove", "--", "matugen"}));

        QCOMPARE(OrigamiClient::packageManagerArgs(pkgs, true, QStringLiteral("ID=opensuse-tumbleweed\n"), allTools),
                 QStringList({"--", "sudo", "zypper", "install", "--", "matugen"}));

        // NixOS is declarative; unsafe package names are rejected.
        QVERIFY(OrigamiClient::packageManagerArgs(pkgs, true, QStringLiteral("ID=nixos\n"), allTools).isEmpty());
        QVERIFY(OrigamiClient::packageManagerArgs({QStringLiteral("-evil")}, true, QStringLiteral("ID=arch\n"), allTools)
                    .isEmpty());
    }

    void appsPageSelectsAndBulkRemoves() {
        DemoOrigamiClient client;
        AppsPage page(&client);
        page.resize(760, 560);
        page.show();
        QVERIFY(page.visibleIds().size() >= 3);

        // Selecting all visible skips protected system entries.
        page.selectVisible();
        QVERIFY(!page.selectedIds().isEmpty());
        for (const auto &a : client.managedApps())
            if (a.isProtected)
                QVERIFY(!page.selectedIds().contains(a.id));

        const int before = client.managedApps().size();
        const int picked = page.selectedIds().size();
        QSignalSpy said(&page, &AppsPage::said);
        page.requestRemoval();
        page.confirmRemoval();
        QCOMPARE(client.managedApps().size(), before - picked);
        QVERIFY(page.selectedIds().isEmpty());
        QCOMPARE(said.count(), 1);
    }

    void framesFloatingModeSettingsRoundTrip() {
        QTemporaryDir dir;
        Settings s(dir.filePath("settings.json"));
        QCOMPARE(s.text("frames.mode"), QString("tiling"));
        QVERIFY(s.set("frames.mode", "floating"));
        QCOMPARE(s.text("frames.mode"), QString("floating"));
        QVERIFY(!s.set("frames.mode", "invalid"));
        QVERIFY(s.boolValue("frames.edgeSnap"));
        QVERIFY(s.boolValue("frames.floatingTitlebars"));
        QVERIFY(s.set("frames.edgeSnap", false));
        QVERIFY(!s.boolValue("frames.edgeSnap"));
    }

    void downloadedLiveWallpapersDisplayThumbnails() {
        QTemporaryDir dir;
        QImage poster(160, 90, QImage::Format_RGB32);
        poster.fill(QColor(0x33, 0x77, 0xbb));
        const QString thumbPath = dir.filePath("motionbgs-1041.jpg");
        QVERIFY(poster.save(thumbPath, "JPEG"));
        const QString videoPath = dir.filePath("motionbgs-1041.mp4");
        {
            QFile f(videoPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("not-a-jpeg");
        }

        // parseSavedWallpapers preserves thumb and previewPath() prefers it over the video path.
        const QByteArray payload = QJsonDocument(QJsonArray{
            QJsonObject{{"id", "1041"}, {"file", videoPath}, {"page", "https://motionbgs.com/dl/hd/1041/"},
                        {"current", true}, {"thumb", thumbPath}},
        }).toJson();
        const auto parsed = OrigamiClient::parseSavedWallpapers(payload);
        QCOMPARE(parsed.size(), 1);
        QCOMPARE(parsed.first().thumb, thumbPath);
        QCOMPARE(parsed.first().previewPath(), thumbPath);

        // WallpaperLibrary loads the video tile thumbnail and shows a poster in preview().
        struct LiveClient : DemoOrigamiClient {
            using OrigamiClient::setSavedWallpapers;
        } client;
        client.setSavedWallpapers(parsed);
        QTemporaryDir config;
        WallpaperLibrary library(&client, nullptr, config.path());
        QCOMPARE(library.grid()->tiles().size(), 1);
        WallTile *tile = library.grid()->tiles().first();
        QCOMPARE(tile->thumbPath(), thumbPath);
        QTRY_VERIFY(tile->hasThumb());

        emit tile->picked();
        auto *preview = library.findChild<QDialog *>("wallpaperPreview");
        QVERIFY(preview != nullptr);
        bool sawPoster = false;
        for (auto *lbl : preview->findChildren<QLabel *>()) {
            if (!lbl->pixmap().isNull())
                sawPoster = true;
        }
        QVERIFY(sawPoster);
        preview->reject();

        // Fallback frame extraction for a raw .mp4 with no pre-cached thumbnail.
        const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
        if (!ffmpeg.isEmpty()) {
            const QString rawMp4 = dir.filePath("generated-live-test.mp4");
            const int rc = QProcess::execute(
                ffmpeg, {"-nostdin", "-y", "-loglevel", "error", "-f", "lavfi", "-i", "color=c=orange:s=160x90:d=0.4",
                         "-pix_fmt", "yuv420p", rawMp4});
            if (rc == 0 && QFileInfo::exists(rawMp4)) {
                QSignalSpy loaded(&Thumbs::get(), &Thumbs::loaded);
                if (Thumbs::get().image(rawMp4).isNull())
                    QTRY_VERIFY_WITH_TIMEOUT(!Thumbs::get().image(rawMp4).isNull(), 10000);
                QVERIFY(!Thumbs::get().image(rawMp4).isNull());
            }
        }
    }

};

QTEST_MAIN(OrigamiTests)
#include "origami_tests.moc"
