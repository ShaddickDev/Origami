#include "mainwindow.h"

#include "displaymanager.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QPainter>
#include <QResizeEvent>
#include <QShortcut>
#include <QVBoxLayout>
#include <utility>

#include "chrome.h"
#include "origamiclient.h"
#include "pages.h"
#include "prismmark.h"
#include "rail.h"
#include "search.h"
#include "spotlightview.h"
#include "settings.h"
#include "style.h"
#include "tactile.h"

MainWindow::MainWindow(Settings *settings, OrigamiClient *client, QWidget *parent)
    : QWidget(parent), m_settings(settings), m_client(client) {
#ifdef ORIGAMI_DEV_BUILD
    setWindowTitle(QStringLiteral("Origami Dev"));
#else
    setWindowTitle(tr("Origami"));
#endif
    setMinimumSize(940, 620);
    resize(1200, 780);
    setAttribute(Qt::WA_TranslucentBackground, true);

    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);

    auto *side = new QWidget;
    side->setFixedWidth(230);
    auto *sideCol = new QVBoxLayout(side);
    sideCol->setContentsMargins(10, 22, 6, 16);
    sideCol->setSpacing(4);
    auto *brand = new QHBoxLayout;
    brand->setContentsMargins(14, 0, 0, 14);
    auto *mark = new PrismMark;
    mark->setFixedSize(44, 44);
    brand->addWidget(mark);
    brand->addSpacing(8);
#ifdef ORIGAMI_DEV_BUILD
    brand->addWidget(new Ink(QStringLiteral("Origami Dev"), 18, QFont::Bold));
#else
    brand->addWidget(new Ink(QStringLiteral("Origami"), 21, QFont::Bold));
#endif
    brand->addStretch(1);
    sideCol->addLayout(brand);
    m_rail = new Rail;
    sideCol->addWidget(m_rail, 1);
    auto *hint = new Ink(tr("Press ? for shortcuts"), 12, QFont::Normal, Ink::Faint);
    hint->setContentsMargins(18, 0, 0, 0);
    sideCol->addWidget(hint);
    row->addWidget(side);

    m_pages = new PageStack;
    row->addWidget(m_pages, 1);

    // Floating quick-search pill anchored cleanly at the bottom-right corner.
    m_searchBtn = new PaperButton(tr("Search    Ctrl + K"), false, this);
    m_searchBtn->setObjectName(QStringLiteral("searchShortcutButton"));
    connect(m_searchBtn, &PaperButton::clicked, this, [this] { spotlight()->setOpen(true); });
    m_searchBtn->adjustSize();

    new Burst(this);
    m_toast = new Toast(this);
    m_help = new HelpOverlay(this);
    placeSearchButton();

    connect(m_rail, &Rail::currentChanged, m_pages, &PageStack::setCurrent);
    connect(m_settings, &Settings::changed, this, [this](const QString &key) {
        if (!m_quiet) {
            m_themeBefore.clear();
            m_toast->say(m_settings->describe(key), [this] { undo(); });
        }
    });
    connect(m_settings, &Settings::problemChanged, this, [this] {
        if (!m_settings->problem().isEmpty())
            m_toast->say(m_settings->problem(), {}, true);
    });
    connect(&Style::get(), &Style::changed, this, &MainWindow::applyPalette);
    const auto syncGlassModule = [this] {
        const auto m = m_client->module(QStringLiteral("origami.glass"));
        if (!m.id.isEmpty())
            Style::get().setGlassModuleEnabled(m.enabled);
    };
    connect(m_client, &OrigamiClient::modulesChanged, this, syncGlassModule);
    syncGlassModule();
    // Saved settings reach the desktop through the modules that use them.
    connect(m_settings, &Settings::saved, m_client, &OrigamiClient::syncModules);
    connect(m_client, &OrigamiClient::moduleDone, this, [this](const QString &id, bool on, bool ok, const QString &error) {
        const QString name = m_client->module(id).name.isEmpty() ? id : m_client->module(id).name;
        if (!ok)
            m_toast->say(on ? tr("Couldn't turn on %1: %2").arg(name, error) : tr("Couldn't remove %1: %2").arg(name, error), {}, true);
        else
            m_toast->say(on ? tr("%1 is on").arg(name) : tr("%1 is off, and everything it changed is back").arg(name),
                         [this, id, on] { m_client->setModule(id, !on); });
    });
    connect(m_client, &OrigamiClient::themeApplied, this,
            [this](const QString &id, const QString &previous, bool ok, const QString &error) {
                QString name = id;
                for (const auto &t : m_client->themes().list)
                    if (t.id == id)
                        name = t.name;
                if (!ok) {
                    m_toast->say(tr("Couldn't put on %1: %2").arg(name, error), {}, true);
                    return;
                }
                m_themeBefore = previous;
                const auto back = [this] { undo(); };
                m_toast->say(tr("Wearing %1").arg(name), previous.isEmpty() ? std::function<void()>() : back);
            });
    // Reload settings quietly whenever origamid writes settings.json directly
    // (profile load or Omagami migration) so UI stays in sync and doesn't clobber them.
    connect(m_client, &OrigamiClient::profileDone, this, [this](const QString &what, const QString &, bool ok, const QString &) {
        if (what == "load" && ok) {
            m_quiet = true;
            m_settings->reload();
            m_quiet = false;
        }
    });
    connect(m_client, &OrigamiClient::omagamiMigrated, this, [this](bool ok, const QStringList &, const QString &) {
        if (ok) {
            m_quiet = true;
            m_settings->reload();
            m_quiet = false;
        }
    });
    connect(m_client, &OrigamiClient::loginDone, this, [this](bool on, bool ok, const QString &error) {
        if (!ok)
            m_toast->say(error.isEmpty() ? tr("Couldn't change the login screen") : error, {}, true);
        else
            m_toast->say(on ? tr("Origami's login screen is on") : tr("SDDM's own login screen is back"));
    });
    connect(m_client, &OrigamiClient::shortcutsDone, this, [this](bool ok, const QString &) {
        if (ok) {
            m_quiet = true;
            m_settings->reload();
            m_quiet = false;
        }
    });

    // Keys, all bound to this window.
    const auto key = [this](const QKeySequence &seq, auto slot) {
        auto *s = new QShortcut(seq, this);
        connect(s, &QShortcut::activated, this, slot);
        return s;
    };
    for (int i = 0; i < 9; ++i)
        key(QKeySequence(QString::number(i + 1)), [this, i] { goTo(i); });
    key(QKeySequence(Qt::CTRL | Qt::Key_PageDown), [this] { goTo(qMin(page() + 1, pageCount() - 1)); });
    key(QKeySequence(Qt::CTRL | Qt::Key_PageUp), [this] { goTo(qMax(page() - 1, 0)); });
    key(QKeySequence(QKeySequence::Undo), [this] { undo(); });
    key(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), [this] { redo(); });
    // ? is typed with Shift on most layouts; both forms on one shortcut, so
    // they're never two shortcuts claiming the same key.
    key(QKeySequence(QStringLiteral("?")), [this] { m_help->setOpen(!m_help->isOpen()); })
        ->setKeys({QKeySequence(QStringLiteral("?")), QKeySequence(Qt::SHIFT | Qt::Key_Question)});
    key(QKeySequence(Qt::Key_Escape), [this] { m_help->setOpen(false); });
    // Spotlight: Ctrl+K, or / as in a browser.
    key(QKeySequence(Qt::CTRL | Qt::Key_K), [this] { spotlight()->setOpen(!spotlight()->isOpen()); })
        ->setKeys({QKeySequence(Qt::CTRL | Qt::Key_K), QKeySequence(Qt::Key_Slash)});
#ifdef ORIGAMI_DEV_BUILD
    key(QKeySequence(Qt::CTRL | Qt::Key_J), [this] { ShowPage(QStringLiteral("ai")); });
#endif
    key(QKeySequence(Qt::Key_Q), [this] { close(); });

    build();
    applyPalette();
    if (!m_settings->problem().isEmpty())
        m_toast->say(m_settings->problem(), {}, true);
}

void MainWindow::build() {
    const int was = m_pages->current();
    m_pages->clear();
    struct Entry {
        QString id, label;
        bool soon;
        QString section;
    };
    const QList<Entry> entries = {
        {"home", tr("Home"), false, {}},
        {"appearance", tr("Themes"), false, tr("Appearance")},
        {"wallpapers", tr("Wallpapers"), false, {}},
        {"style", tr("Style & Glass"), false, {}},
        {"desktop", tr("Desktop"), false, tr("Workspace")},
        {"controls", tr("Search & Keys"), false, {}},
        {"apps", tr("Apps"), false, tr("System")},
        {"general", tr("Preferences"), false, {}},
#ifdef ORIGAMI_DEV_BUILD
        {"ai", QStringLiteral("AI Prompter"), false, QStringLiteral("Dev")},
#endif
    };
    const auto say = [this](const QString &message, bool problem) { m_toast->say(message, {}, problem); };
    QList<Rail::Entry> rail;
    m_ids.clear();
    for (const Entry &e : entries) {
        rail.append({e.id, e.label, e.soon, e.section});
        m_ids.append(e.id);
        QWidget *w = nullptr;
        if (e.id == "home")
            w = Pages::home(m_settings, m_client, [this](const QString &id) {
                if (id == "kill")
                    emit disableRequested();
                else
                    ShowPage(id);
            });
#ifdef ORIGAMI_DEV_BUILD
        else if (e.id == "ai")
            w = Pages::aiPrompter(m_client, say, [this] {
                m_quiet = true;
                m_settings->reload();
                m_quiet = false;
            });
#endif
        else if (e.id == "appearance")
            w = Pages::appearance(m_settings, m_client, say);
        else if (e.id == "wallpapers")
            w = Pages::wallpapers(m_settings, m_client, say);
        else if (e.id == "style")
            w = Pages::style(m_settings, m_client, say);
        else if (e.id == "desktop")
            w = Pages::desktop(m_settings, m_client, say);
        else if (e.id == "controls")
            w = Pages::controls(m_settings, m_client, say, [this] { spotlight()->setOpen(true); });
        else if (e.id == "apps")
            w = Pages::apps(m_client, say);
        else if (e.id == "general")
            w = Pages::general(m_settings, m_client, say, [this] { emit disableRequested(); });
        m_pages->addPage(w);
    }
    m_rail->setEntries(rail);
    if (was > 0 && was < m_ids.size()) {
        m_rail->setCurrent(was);
        m_pages->setCurrent(was);
    }
}

void MainWindow::retranslate() {
#ifdef ORIGAMI_DEV_BUILD
    setWindowTitle(QStringLiteral("Origami Dev"));
#else
    setWindowTitle(tr("Origami"));
#endif
    if (m_searchBtn)
        m_searchBtn->setText(tr("Search    Ctrl + K"));
    build();
    placeSearchButton();
}

int MainWindow::page() const { return m_rail->current(); }
int MainWindow::pageCount() const { return m_rail->count(); }
QString MainWindow::pageId(int index) const { return m_ids.value(index); }
QString MainWindow::currentTab() const { return Pages::currentTab(m_pages->page(page())); }

void MainWindow::goTo(int index) {
    if (index >= 0 && index < pageCount())
        m_rail->setCurrent(index);
}

void MainWindow::undo() {
    // Putting a theme on was the last thing done: take it off again.
    if (!m_themeBefore.isEmpty()) {
        m_client->setTheme(std::exchange(m_themeBefore, QString()));
        return;
    }
    m_quiet = true;
    const QString key = m_settings->undo();
    m_quiet = false;
    m_toast->say(key.isEmpty() ? tr("Nothing to undo") : tr("Undone · %1").arg(m_settings->describe(key)));
}

void MainWindow::redo() {
    m_quiet = true;
    const QString key = m_settings->redo();
    m_quiet = false;
    m_toast->say(key.isEmpty() ? tr("Nothing to redo") : tr("Redone · %1").arg(m_settings->describe(key)),
                 key.isEmpty() ? std::function<void()>() : [this] { undo(); });
}

void MainWindow::applyPalette() {
    const Style &st = Style::get();
    QPalette pal;
    pal.setColor(QPalette::Window, st.ground());
    pal.setColor(QPalette::WindowText, st.ink());
    pal.setColor(QPalette::Base, st.paper());
    pal.setColor(QPalette::Text, st.ink());
    pal.setColor(QPalette::Button, st.paperHi());
    pal.setColor(QPalette::ButtonText, st.ink());
    pal.setColor(QPalette::Highlight, st.accent());
    pal.setColor(QPalette::HighlightedText, st.onAccent());
    pal.setColor(QPalette::ToolTipBase, st.paperHi());
    pal.setColor(QPalette::ToolTipText, st.ink());
    QApplication::setPalette(pal);
    // Thin scrollbars that sit on the paper.
    qApp->setStyleSheet(QStringLiteral(
                            "QScrollArea { background: transparent; }"
                            "QScrollBar:vertical { background: transparent; width: 10px; margin: 4px 2px; }"
                            "QScrollBar::handle:vertical { background: %1; border-radius: 3px; min-height: 40px; }"
                            "QScrollBar::handle:vertical:hover { background: %2; }"
                            "QScrollBar::add-line, QScrollBar::sub-line { height: 0; }"
                            "QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }")
                            .arg(Style::alpha(st.ink(), 0.18).name(QColor::HexArgb),
                                 Style::alpha(st.ink(), 0.32).name(QColor::HexArgb)));
    for (QWidget *w : findChildren<QWidget *>())
        w->update();
    update();
}

void MainWindow::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    // Clear with CompositionMode_Source so translucent glass repaints cleanly
    // with zero alpha accumulation when sliders or themes update live.
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.fillRect(rect(), st.windowGround());
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
    // The side is a shade deeper, with a subtle crease down its edge.
    const int side = 230, x = isRightToLeft() ? width() - side : 0;
    p.fillRect(QRect(x, 0, side, height()), st.sidebarGround());
    p.fillRect(QRect(isRightToLeft() ? x : side - 1, 0, 1, height()), st.cardBorder());
    if (st.glassActive() && st.glassStyle() == "liquid") {
        const qreal shine = qBound<qreal>(0.0, st.glassHighlights() / 100.0, 1.0);
        // Subtle top glass sheen and crisp inner catchlight rim that respond live.
        QLinearGradient sheen(0, 0, 0, qMin(height(), 180));
        sheen.setColorAt(0.0, QColor(255, 255, 255, int((st.light() ? 28 : 16) * (0.35 + 0.65 * shine))));
        sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.fillRect(QRect(0, 0, width(), qMin(height(), 180)), sheen);
        QLinearGradient rim(0, 0, width(), height());
        rim.setColorAt(0.0, QColor(255, 255, 255, int(68 * shine)));
        rim.setColorAt(0.4, QColor(255, 255, 255, int(14 * shine)));
        rim.setColorAt(1.0, QColor(255, 255, 255, int(42 * shine)));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QBrush(rim), 1.0));
        p.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
    }
}

namespace {
// Inside the app a page result just turns the page.
class AppRunner : public Runner {
public:
    explicit AppRunner(MainWindow *window) : m_window(window) {}
    void run(const Hit &hit, OrigamiClient *client) override {
        if (hit.kind == Hit::Page)
            m_window->ShowPage(hit.id);
        else
            Runner::run(hit, client);
    }

private:
    MainWindow *m_window;
};
} // namespace

void MainWindow::setSearch(Search *search) { m_search = search; }

SpotlightOverlay *MainWindow::spotlight() {
    if (!m_spotlight) {
        if (!m_search) {
            m_catalog = new Catalog({}, {}, this);
            m_search = new Search(m_catalog, m_client, m_settings, {}, this);
        }
        m_runner = new AppRunner(this);
        auto *view = new SpotlightView(m_search, m_client, m_runner);
        m_spotlight = new SpotlightOverlay(view, this);
    }
    return m_spotlight;
}

void MainWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    placeSearchButton();
}

void MainWindow::placeSearchButton() {
    if (!m_searchBtn)
        return;
    const QSize sz = m_searchBtn->sizeHint();
    m_searchBtn->resize(sz);
    m_searchBtn->move(width() - sz.width() - 22, height() - sz.height() - 18);
    m_searchBtn->raise();
    if (m_toast)
        m_toast->raise();
    if (m_help)
        m_help->raise();
    if (m_spotlight)
        m_spotlight->raise();
}

void MainWindow::ShowPage(const QString &id) {
    // Route both top-level category ids and specific feature/tab ids cleanly.
    QString target = id;
    QString tab;
    if (id == "browse" || id == "studio" || id == "schedule" || id == "themes") {
        target = QStringLiteral("appearance");
        tab = id;
    } else if (id == "library" || id == "palette" || id == "pictures" || id == "sources" || id == "motion") {
        target = QStringLiteral("wallpapers");
        tab = id;
    } else if (id == "glass" || id == "colours" || id == "lock") {
        target = QStringLiteral("style");
        tab = id;
    } else if (id == "frames" || id == "displays") {
        target = QStringLiteral("desktop");
        tab = QStringLiteral("frames");
    } else if (id == "bar" || id == "shells") {
        target = QStringLiteral("desktop");
        tab = id;
    } else if (id == "spotlight" || id == "shortcuts") {
        target = QStringLiteral("controls");
        tab = id;
    } else if (id == "profiles" || id == "advanced") {
        target = QStringLiteral("general");
        tab = id;
    } else if (id == "interface" || id == "preferences") {
        target = QStringLiteral("general");
        tab = QStringLiteral("preferences");
    }
    const int i = int(m_ids.indexOf(target));
    if (i >= 0) {
        goTo(i);
        if (!tab.isEmpty())
            Pages::selectTab(m_pages->page(i), tab);
    }
    if (id == "displays")
        if (auto *d = m_pages->page(page())->findChild<DisplayManager *>(); d && !d->isOpen())
            d->setOpen(true);
    if (!isActiveWindow()) {
        show();
        raise();
        activateWindow();
    }
}
