#include "mainwindow.h"

#include "displaymanager.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QPainter>
#include <QMouseEvent>
#include <QScrollArea>
#include <QTimer>
#include <algorithm>
#include <QLineEdit>
#include <QListWidget>
#include <QLabel>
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
    setWindowTitle(tr("Origami"));
    setMinimumSize(940, 620);
    resize(1200, 780);
    setAttribute(Qt::WA_TranslucentBackground, true);
    qApp->installEventFilter(this);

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
    brand->addWidget(new Ink(QStringLiteral("Origami"), 21, QFont::Bold));
    brand->addStretch(1);
    sideCol->addLayout(brand);
    m_homeSearch = new QWidget(this);
    auto *searchCol = new QVBoxLayout(m_homeSearch);
    searchCol->setContentsMargins(0, 0, 0, 0);
    auto *field = new QLineEdit(m_homeSearch);
    field->setAccessibleName(tr("Search settings"));
    field->setPlaceholderText(tr("Search Origami settings…"));
    field->setFixedHeight(54);
    field->setObjectName("settingsSearch");
    field->setClearButtonEnabled(true);
    auto *prompt = new QHBoxLayout(field);
    prompt->setContentsMargins(16, 0, 14, 0);
    auto *lens = new QLabel(field);
    lens->setAttribute(Qt::WA_TransparentForMouseEvents);
    prompt->addWidget(lens);
    prompt->addStretch();
    auto *shortcut = new QLabel(tr("Ctrl + F"), field);
    shortcut->setAttribute(Qt::WA_TransparentForMouseEvents);
    prompt->addWidget(shortcut, 0, Qt::AlignVCenter);
    const auto restyleSearch = [field, lens, shortcut] {
        const auto &st = Style::get();
        field->setFont(st.font(16));
        field->setStyleSheet(QStringLiteral(
            "QLineEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 16px; }"
            "QLineEdit:hover { border-color: %4; } QLineEdit:focus { border-color: %5; }")
            .arg(st.paper().name(), st.ink().name(), st.cardBorder().name(),
                 st.inkFaint().name(), st.accent().name()));
        auto palette = field->palette();
        palette.setColor(QPalette::PlaceholderText, st.inkSoft());
        field->setPalette(palette);
        QPixmap icon(44, 44);
        icon.setDevicePixelRatio(2);
        icon.fill(Qt::transparent);
        QPainter painter(&icon);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(st.accent(), 2, Qt::SolidLine, Qt::RoundCap));
        painter.drawEllipse(QRectF(2, 2, 14, 14));
        painter.drawLine(14, 14, 20, 20);
        painter.end();
        lens->setPixmap(icon);
        shortcut->setFont(st.font(12, QFont::DemiBold));
        shortcut->setStyleSheet(QStringLiteral(
            "background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 4px 8px;")
            .arg(st.paperHi().name(), st.inkSoft().name(), st.cardBorder().name()));
        field->setTextMargins(48, 0, shortcut->sizeHint().width() + 24, 0);
    };
    restyleSearch();
    connect(&Style::get(), &Style::changed, field, restyleSearch);
    connect(field, &QLineEdit::textChanged, shortcut, [shortcut](const QString &text) {
        shortcut->setVisible(text.isEmpty());
    });
    searchCol->addWidget(field);
    auto *results = new QListWidget;
    results->setFrameShape(QFrame::NoFrame);
    results->setStyleSheet("QListWidget {background: transparent;} QListWidget::item {padding: 8px;}");
    searchCol->addWidget(results);
    results->hide();
    m_rail = new Rail;
    auto *scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(m_rail);
    m_rail->setAutoFillBackground(false);
    sideCol->addWidget(scroll, 1);
    connect(m_rail, &Rail::currentChanged, this, [this, scroll, field](int i) {
        field->clear();
        scroll->ensureVisible(0, int(m_rail->entryRect(i).center().y()), 0, 24);
        m_pages->setCurrent(i);
        if (pageId(i) == "displays")
            m_pages->page(i)->findChild<DisplayManager *>()->setOpen(true);
        remember();
    });
    connect(field, &QLineEdit::textChanged, this, [this, results](const QString &text) {
        const QString query = text.trimmed();
        results->setVisible(!query.isEmpty());
        results->clear();
        if (query.isEmpty()) return;
        QList<Hit> matches;
        for (auto hit : Search::pages()) {
            hit.score = qMax(Search::match(query, hit.title), Search::match(query, hit.subtitle) * 0.55);
            if (hit.score > 0) matches.append(hit);
        }
        // Bound dials, switches and sliders also have direct destinations.
        for (const auto &spec : Settings::specs()) {
            if (spec.key == "glass.blur" || spec.key == "frames.gapsIn") continue;
            const auto controls = m_pages->findChildren<QWidget *>(spec.key);
            const auto available = [this](QWidget *control) {
                auto *body = control;
                while (body->parentWidget() != m_pages && !body->property("tabId").isValid())
                    body = body->parentWidget();
                return control->isVisibleTo(body);
            };
            if (std::none_of(controls.begin(), controls.end(), available)) continue;
            Hit hit;
            hit.id = spec.key;
            hit.title = m_settings->describe(spec.key);
            hit.subtitle = spec.key;
            hit.score = qMax(Search::match(query, hit.title), Search::match(query, spec.key) * 0.5);
            if (hit.score > 0) matches.append(hit);
        }
        std::stable_sort(matches.begin(), matches.end(), [](const Hit &a, const Hit &b) { return a.score > b.score; });
        for (const auto &hit : matches) {
            auto *item = new QListWidgetItem(hit.title, results);
            item->setData(Qt::UserRole, hit.id);
            item->setToolTip(hit.subtitle);
        }
        if (matches.isEmpty())
            (new QListWidgetItem(tr("No settings found"), results))->setFlags(Qt::NoItemFlags);
        else
            results->setCurrentRow(0);
        results->setFixedHeight(qMin(5, results->count()) * results->sizeHintForRow(0));
    });
    const auto choose = [this, field, results] {
        auto *item = results->currentItem();
        if (!item) return;
        const QString id = item->data(Qt::UserRole).toString();
        if (id.isEmpty()) return;
        field->clear();
        m_rail->setFocus();
        ShowPage(id);
    };
    connect(field, &QLineEdit::returnPressed, this, choose);
    connect(results, &QListWidget::itemClicked, this, choose);
    connect(results, &QListWidget::itemActivated, this, choose);
    for (auto direction : {Qt::Key_Up, Qt::Key_Down}) {
        auto *arrow = new QShortcut(QKeySequence(direction), field);
        arrow->setContext(Qt::WidgetShortcut);
        connect(arrow, &QShortcut::activated, field, [results, direction] {
            if (results->count())
                results->setCurrentRow(qBound(0, results->currentRow() + (direction == Qt::Key_Up ? -1 : 1), results->count()-1));
        });
    }
    auto *hint = new Ink(tr("Press ? for shortcuts"), 12, QFont::Normal, Ink::Faint);
    hint->setContentsMargins(18, 0, 0, 0);
    sideCol->addWidget(hint);
    row->addWidget(side);

    m_pages = new PageStack;
    row->addWidget(m_pages, 1);

    new Burst(this);
    m_toast = new Toast(this);
    m_help = new HelpOverlay(this);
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
    key(QKeySequence(Qt::ALT | Qt::Key_Left), [this] { travel(-1); });
    key(QKeySequence(Qt::ALT | Qt::Key_Right), [this] { travel(1); });
    key(QKeySequence::Find, [this, field] {
        if (pageId(page()) != "home") ShowPage("home");
        field->setFocus();
        field->selectAll();
        if (auto *area = m_pages->page(page())->findChild<QScrollArea *>())
            area->ensureWidgetVisible(field, 0, 80);
    });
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
    key(QKeySequence(Qt::Key_Escape), [this, field] { field->clear(); m_help->setOpen(false); });
    // Spotlight: Ctrl+K, or / as in a browser.
    key(QKeySequence(Qt::CTRL | Qt::Key_K), [this] { spotlight()->setOpen(!spotlight()->isOpen()); })
        ->setKeys({QKeySequence(Qt::CTRL | Qt::Key_K), QKeySequence(Qt::Key_Slash)});
    key(QKeySequence(Qt::Key_Q), [this] { close(); });

    build();
    m_rail->setFocus();
    remember();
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
        {"glass", tr("Glass"), false, {}},
        {"colours", tr("Colours & Fonts"), false, {}},
        {"lock", tr("Lock & Login"), false, {}},
        {"bar", tr("Bar & Island"), false, tr("Desktop")},
        {"frames", tr("Windows"), false, {}},
        {"displays", tr("Displays"), false, {}},
        {"spotlight", tr("Spotlight"), false, {}},
        {"shortcuts", tr("Shortcuts"), false, {}},
        {"apps", tr("Apps"), false, tr("System")},
        {"profiles", tr("Profiles"), false, {}},
        {"shells", tr("Shells"), false, {}},
        {"general", tr("Preferences"), false, {}},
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
                ShowPage(id);
            }, m_homeSearch);
        else if (e.id == "appearance")
            w = Pages::appearance(m_settings, m_client, say);
        else if (e.id == "wallpapers")
            w = Pages::wallpapers(m_settings, m_client, say);
        else if (e.id == "glass")
            w = Pages::glass(m_settings, m_client, say);
        else if (e.id == "colours")
            w = Pages::colours(m_settings, m_client, say);
        else if (e.id == "lock")
            w = Pages::lock(m_settings, m_client);
        else if (e.id == "bar")
            w = Pages::bar(m_settings, m_client);
        else if (e.id == "frames")
            w = Pages::frames(m_settings, m_client, say);
        else if (e.id == "displays")
            w = Pages::displays(m_client, say);
        else if (e.id == "profiles")
            w = Pages::profiles(m_client, say);
        else if (e.id == "shells")
            w = Pages::shells(m_client, say);
        else if (e.id == "shortcuts")
            w = Pages::shortcuts(m_settings, m_client, say);
        else if (e.id == "spotlight")
            w = Pages::spotlight(m_settings, m_client, [this] { spotlight()->setOpen(true); });
        else if (e.id == "apps")
            w = Pages::apps(m_client, say);
        else if (e.id == "general")
            w = Pages::general(m_settings, [this] { emit disableRequested(); });
        m_pages->addPage(w);
        Pages::onTabChanged(w, [this] { remember(); });
    }
    m_rail->setEntries(rail);
    m_rail->setMinimumHeight(m_rail->sizeHint().height());
    if (was > 0 && was < m_ids.size()) {
        m_rail->setCurrent(was);
        m_pages->setCurrent(was);
    }
}

void MainWindow::retranslate() {
    setWindowTitle(tr("Origami"));
    build();
}

int MainWindow::page() const { return m_rail->current(); }
int MainWindow::pageCount() const { return m_rail->count(); }
QString MainWindow::pageId(int index) const { return m_ids.value(index); }
QString MainWindow::currentTab() const {
    const QString tab = Pages::currentTab(m_pages->page(page()));
    return tab.isEmpty() ? pageId(page()) : tab;
}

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

void MainWindow::remember() {
    if (m_navigating)
        return;
    const QString route = currentTab();
    if (m_history.value(m_cursor) != route) {
        m_history = m_history.mid(0, m_cursor + 1);
        m_history.append(route);
        if (m_history.size() > 100) m_history.removeFirst();
        m_cursor = m_history.size() - 1;
    }
}

void MainWindow::travel(int step) {
    if (m_cursor + step < 0 || m_cursor + step >= m_history.size())
        return;
    m_cursor += step;
    ShowPage(m_history.at(m_cursor));
}

void MainWindow::ShowPage(const QString &id) {
    static const QHash<QString, QString> aliases = {
        {"style","glass"}, {"desktop","frames"}, {"controls","spotlight"}, {"interface","preferences"},
        {"windows","frames"}, {"monitor","displays"}, {"keyboard","shortcuts"}, {"island","bar"},
        {"blur","glass"}, {"gaps","frames"}
    };
    const QString anchor = id == "blur" ? "glass.blur" : id == "gaps" ? "frames.gapsIn" : id;
    const bool setting = anchor.contains('.') && std::any_of(Settings::specs().cbegin(), Settings::specs().cend(),
        [&anchor](const Settings::Spec &spec) { return spec.key == anchor; });
    m_navigating = true;
    for (int i = 0; i < pageCount(); ++i) {
        QWidget *w = m_pages->page(i);
        QString route = aliases.value(id, id);
        if (setting) {
            auto *control = w->findChild<QWidget *>(anchor);
            if (!control) continue;
            route = pageId(i);
            for (auto *parent = control; parent && parent != w; parent = parent->parentWidget()) {
                if (parent->property("tabId").isValid()) {
                    route = parent->property("tabId").toString();
                    break;
                }
            }
        }
        if (!Pages::selectTab(w, route) && pageId(i) != route) continue;
        goTo(i);
        if (setting) {
            QTimer::singleShot(0, w, [w, anchor] {
                for (auto *control : w->findChildren<QWidget *>(anchor)) {
                    if (!control->isVisible()) continue;
                    if (auto *scroll = w->findChild<QScrollArea *>())
                        scroll->ensureWidgetVisible(control, 20, 80);
                    control->setFocus();
                    break;
                }
            });
        }
        break;
    }
    m_navigating = false;
    remember();
    if (!isActiveWindow()) {
        show();
        raise();
        activateWindow();
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick) {
        const auto button = static_cast<QMouseEvent *>(event)->button();
        if (button == Qt::BackButton || button == Qt::ForwardButton) {
            auto *widget = qobject_cast<QWidget *>(watched);
            if (widget && widget->window() == this) {
                travel(button == Qt::BackButton ? -1 : 1);
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}
