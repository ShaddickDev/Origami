#include <QMouseEvent>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "barview.h"
#include "hotkey.h"
#include "settings.h"
#include "snapview.h"
#include "style.h"
#include "theme.h"

namespace {
void click(QWidget *w, QPointF at) {
    QMouseEvent move(QEvent::MouseMove, at, w->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &move);
    QMouseEvent press(QEvent::MouseButtonPress, at, w->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, w->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &release);
}
} // namespace

class BarTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    Theme *m_theme = nullptr;
    Settings *m_settings = nullptr;

    BarView *bar(DemoOrigamiClient *client, const QSize &screen = {1920, 1080}) {
        auto *b = new BarView(client, m_settings, "DP-1");
        b->resize(b->wanted(screen));
        return b;
    }

private slots:
    void snapPicksAZoneThenFillsTheRest() {
        SnapView v;
        v.setLayouts({{"halves", {QRectF(0, 0, 0.5, 1), QRectF(0.5, 0, 0.5, 1)}},
                      {"thirds", {QRectF(0, 0, 1. / 3, 1), QRectF(1. / 3, 0, 1. / 3, 1), QRectF(2. / 3, 0, 1. / 3, 1)}}});
        v.setFrames({{"0x1", "Terminal", "~", true}, {"0x2", "Browser", "Docs", false}, {"0x3", "Editor", "notes", false}});
        v.resize(v.sizeHint());
        v.show();
        QSignalSpy put(&v, &SnapView::put);
        QSignalSpy done(&v, &SnapView::finished);
        // Right three times: past the halves into the thirds' second zone.
        for (int i = 0; i < 3; ++i)
            QTest::keyClick(&v, Qt::Key_Right);
        QCOMPARE(v.layoutIndex(), 1);
        QCOMPARE(v.zoneIndex(), 1);
        QTest::keyClick(&v, Qt::Key_Return);
        QCOMPARE(put.size(), 1);
        QCOMPARE(put[0], QVariantList({"thirds", 1, QString()}));
        QVERIFY(v.isFilling());
        QCOMPARE(v.fillingZone(), 0);
        QTest::keyClick(&v, Qt::Key_Down);
        QTest::keyClick(&v, Qt::Key_Return);
        QCOMPARE(put[1], QVariantList({"thirds", 0, "0x3"}));
        QCOMPARE(v.fillingZone(), 2);
        // A click on the last frame left fills the last zone, and it's done.
        v.resize(v.sizeHint());
        QTest::mouseClick(&v, Qt::LeftButton, {}, v.frameRowRect(0).center().toPoint());
        QCOMPARE(put[2], QVariantList({"thirds", 2, "0x2"}));
        QCOMPARE(done.size(), 1);
    }

    void snapClosesOnEscape() {
        SnapView v;
        v.setLayouts({{"halves", {QRectF(0, 0, 0.5, 1), QRectF(0.5, 0, 0.5, 1)}}});
        QSignalSpy done(&v, &SnapView::finished);
        QTest::keyClick(&v, Qt::Key_Escape);
        QCOMPARE(done.size(), 1);
    }

    void initTestCase() {
        m_theme = new Theme(m_dir.filePath("theme"), this);
        Style::get().install(m_theme, nullptr);
    }

    void init() {
        delete m_settings;
        QFile::remove(m_dir.filePath("settings.json"));
        m_settings = new Settings(m_dir.filePath("settings.json"), this);
        m_settings->set("interface.motion", "off");
        Style::get().install(m_theme, m_settings);
    }

    void shapesFitTheScreen() {
        DemoOrigamiClient client;
        std::unique_ptr<BarView> b(bar(&client));
        QCOMPARE(b->wanted({1920, 1080}), QSize(1920, 36));
        m_settings->set("bar.style", "island");
        const QSize island = b->wanted({1920, 1080});
        QVERIFY(island.width() < 900 && island.width() > 150);
        QCOMPARE(island.height(), 36 + 6);
        m_settings->set("bar.position", "left");
        QVERIFY(b->vertical());
        QCOMPARE(b->wanted({1920, 1080}).width(), 36 + 6);
        QVERIFY(b->title().isEmpty());
    }

    void settingsReshapeTheBar() {
        DemoOrigamiClient client;
        std::unique_ptr<BarView> b(bar(&client));
        QSignalSpy shape(b.get(), &BarView::shapeChanged);
        m_settings->set("bar.position", "bottom");
        m_settings->set("bar.style", "floating");
        QCOMPARE(shape.count(), 2);
        b->resize(b->wanted({1920, 1080}));
        // Floating: off the edge, and in from the sides.
        QCOMPARE(b->panel().bottom(), qreal(b->height() - 6));
        QCOMPARE(b->panel().left(), qreal(6));
    }

    void workspacesAndThePrismAnswerClicks() {
        DemoOrigamiClient client;
        std::unique_ptr<BarView> b(bar(&client));
        // Only this screen's workspaces.
        QVERIFY(!b->chipRect("1").isEmpty());
        QVERIFY(b->chipRect("6").isEmpty());
        click(b.get(), b->chipRect("3").center());
        QCOMPARE(client.calls.last(), QString("focusWorkspace 3"));
        QSignalSpy open(b.get(), &BarView::openApp);
        click(b.get(), b->prismRect().center());
        QCOMPARE(open.count(), 1);
        QCOMPARE(b->title(), QString("Notes"));
    }

    void scrollingWalksTheWorkspaces() {
        DemoOrigamiClient client;
        std::unique_ptr<BarView> b(bar(&client));
        QWheelEvent down(QPointF(50, 10), QPointF(50, 10), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                         Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(b.get(), &down);
        QCOMPARE(client.calls.last(), QString("focusWorkspace 3"));
    }

    void autohideTucksItAway() {
        m_settings->set("bar.autohide", true);
        DemoOrigamiClient client;
        std::unique_ptr<BarView> b(bar(&client));
        QVERIFY(b->tucked());
        // Off screen but for the sliver at the edge.
        QVERIFY(b->panel().bottom() < 6);
        m_settings->set("bar.autohide", false);
        QVERIFY(!b->tucked());
        QCOMPARE(b->panel().top(), qreal(0));
    }

    void spotlightKeyNeverTakesOmarchys() {
        const auto bind = [](int mods, const char *key, const char *submap, const char *what) {
            return QStringLiteral("{\"modmask\":%1,\"key\":\"%2\",\"submap\":\"%3\",\"description\":\"%4\"}")
                .arg(mods)
                .arg(key, submap, what);
        };
        const auto list = [](const QStringList &binds) { return ('[' + binds.join(',') + ']').toUtf8(); };
        const QByteArray mine = list({bind(64, "PERIOD", "", "Origami Spotlight")});
        const QByteArray theirs = list({bind(64, "period", "", "Emoji picker")});
        const QByteArray other = list({bind(68, "PERIOD", "", "Transcode"), bind(64, "PERIOD", "resize", "Grow")});
        QVERIFY(Hotkey::isFree("[]", 64, "PERIOD", "Origami Spotlight"));
        QVERIFY(Hotkey::isFree(mine, 64, "PERIOD", "Origami Spotlight"));
        QVERIFY(Hotkey::isFree(other, 64, "PERIOD", "Origami Spotlight"));
        QString owner;
        QVERIFY(!Hotkey::isFree(theirs, 64, "PERIOD", "Origami Spotlight", &owner));
        QCOMPARE(owner, QString("Emoji picker"));
    }

    void spotlightKeyIsQuotedLua() {
        QCOMPARE(Hotkey::bindLua("SUPER + PERIOD", "run \"x\"", "Origami Spotlight"),
                 QString("hl.unbind(\"SUPER + PERIOD\"); hl.bind(\"SUPER + PERIOD\", hl.dsp.exec_cmd(\"run \\\"x\\\"\"), "
                         "{ description = \"Origami Spotlight\" })"));
        QCOMPARE(Hotkey::unbindLua("SUPER + PERIOD"), QString("hl.unbind(\"SUPER + PERIOD\")"));
        QCOMPARE(Hotkey::bindLua("SUPER + Super_L", "run", "Origami Spotlight (tap Super)", true),
                 QString("hl.unbind(\"SUPER + Super_L\"); hl.bind(\"SUPER + Super_L\", hl.dsp.exec_cmd(\"run\"), "
                         "{ description = \"Origami Spotlight (tap Super)\", release = true })"));
    }

    void superTapNeverTakesAUsedSuperKey() {
        const auto list = [](const char *json) { return QByteArray(json); };
        const QString me = "Origami Spotlight (tap Super)";
        QVERIFY(Hotkey::isFree("[]", 64, "Super_L", me));
        // Super + some other key is no claim on Super_L.
        QVERIFY(Hotkey::isFree(list(R"([{"modmask":64,"key":"PERIOD","submap":"","description":"x"}])"), 64, "Super_L", me));
        // Super_L bound with no modifiers, or Super, is someone else's.
        QString owner;
        QVERIFY(!Hotkey::isFree(list(R"([{"modmask":0,"key":"Super_L","submap":"","description":"Launcher"}])"), 64,
                                "Super_L", me, &owner));
        QCOMPARE(owner, QString("Launcher"));
        QVERIFY(!Hotkey::isFree(list(R"([{"modmask":64,"key":"SUPER_L","submap":"","description":"Menu"}])"), 64,
                                "Super_L", me));
    }

    void autohideMaskFollowsResizeAndWheelIgnoresZeroDelta() {
        QTemporaryDir dir;
        Settings settings(dir.filePath("settings.json"));
        settings.set("bar.position", "bottom");
        settings.set("bar.autohide", true);
        DemoOrigamiClient client;
        BarView bar(&client, &settings, "DP-1");
        const QSize oldSize = bar.size();
        bar.resize(1920, 36);
        QResizeEvent resized(QSize(1920, 36), oldSize);
        QCoreApplication::sendEvent(&bar, &resized);
        QVERIFY(!bar.mask().isEmpty());
        QVERIFY(bar.rect().contains(bar.mask().boundingRect()));
        QCOMPARE(bar.mask().boundingRect().width(), 1920);
        settings.set("bar.autohide", false);
        QVERIFY(bar.mask().isEmpty());

        const int before = client.calls.size();
        QWheelEvent zero(QPointF(100, 18), QPointF(100, 18), QPoint(), QPoint(0, 0), Qt::NoButton, Qt::NoModifier,
                         Qt::ScrollEnd, false);
        QCoreApplication::sendEvent(&bar, &zero);
        QCOMPARE(client.calls.size(), before);
    }

    void snapViewWrapsCustomLayoutsIntoRows() {
        SnapView view;
        QList<SnapView::Layout> layouts;
        for (int i = 0; i < 8; ++i)
            layouts.append({QStringLiteral("l%1").arg(i), {QRectF(0, 0, 0.5, 1), QRectF(0.5, 0, 0.5, 1)}});
        view.setLayouts(layouts);
        QCOMPARE(view.miniRect(0).top(), view.miniRect(5).top());
        QVERIFY(view.miniRect(6).top() > view.miniRect(0).bottom());
        QVERIFY(view.sizeHint().width() < 1200);
    }

    void hotkeyParsesCustomCombos() {
        int mask = 0;
        QString key;
        QVERIFY(Hotkey::parseKeys("SUPER + ALT + P", &mask, &key));
        QCOMPARE(mask, 72);
        QCOMPARE(key, QString("P"));
        QVERIFY(Hotkey::parseKeys("SUPER + Super_L", &mask, &key));
        QCOMPARE(mask, 64);
        QCOMPARE(key, QString("Super_L"));
        QVERIFY(!Hotkey::parseKeys("", &mask, &key));
    }
};

QTEST_MAIN(BarTests)
#include "bar_tests.moc"
