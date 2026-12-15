#include "pages.h"

#include <QDesktopServices>
#include <QGridLayout>
#include <QStandardPaths>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QStyle>
#include <QMouseEvent>
#include <QSignalBlocker>
#include <QtMath>
#include <QTime>
#include <QUrl>
#include <QVBoxLayout>
#include <pwd.h>
#include <unistd.h>

#include "appspage.h"
#include "barplacer.h"
#include "chrome.h"
#include "dial.h"
#include "displaymanager.h"
#include "foldswitch.h"
#include "home.h"
#include "extras.h"
#include "movingbrowser.h"
#include "prismmark.h"
#include "rail.h"
#include "prefixkeys.h"
#include "settings.h"
#include "shellcard.h"
#include "shortcutspage.h"
#include "liquidcard.h"
#include "ownlayouts.h"
#include "solidapps.h"
#include "themecatalog.h"
#include "thememanager.h"
#include "themestudio.h"
#include "wallpaperpage.h"
#include "wallpaperlibrary.h"
#include "wallpapersources.h"
#include "specimen.h"
#include "stage.h"
#include "style.h"

namespace {

// A module's own switch: on applies it to the desktop through origamid, off
// puts back everything it changed. Greyed while origamid isn't there, while
// another module is changing, or when the module doesn't fit this desktop.
FoldRow *moduleRow(OrigamiClient *client, const QString &id, const QString &title, const QString &about) {
    auto *use = new FoldRow(title, about);
    const auto show = [use, client, id] {
        const auto m = client->module(id);
        use->fold()->setChecked(m.enabled);
        use->setEnabled(client->status() == OrigamiClient::Status::Ready && client->busyModule().isEmpty() && m.fits);
    };
    show();
    QObject::connect(client, &OrigamiClient::modulesChanged, use, show);
    QObject::connect(client, &OrigamiClient::statusChanged, use, show);
    QObject::connect(use->fold(), &FoldSwitch::toggled, client, [client, id](bool on) { client->setModule(id, on); });
    return use;
}

// A tabbed category body: a ChipRow tab strip above a set of content panes,
// only the active pane visible so scroll height fits the current tab cleanly.
class TabDeck : public QWidget {
public:
    struct Tab {
        QString id, label;
        QWidget *body;
    };

    explicit TabDeck(const QList<Tab> &tabs, QScrollArea *scroll, QWidget *parent = nullptr)
        : QWidget(parent), m_scroll(scroll) {
        setObjectName(QStringLiteral("tabDeck"));
        auto *col = new QVBoxLayout(this);
        col->setContentsMargins(0, 0, 0, 0);
        col->setSpacing(16);
        m_bar = new ChipRow;
        m_bar->setObjectName(QStringLiteral("categoryTabs"));
        QList<ChipRow::Chip> chips;
        for (const Tab &t : tabs) {
            chips.append({t.id, t.label});
            m_tabs.append(t);
            t.body->setProperty("tabId", t.id);
            t.body->setVisible(false);
        }
        m_bar->setChips(chips);
        m_bar->setVisible(tabs.size() > 1);

        for (const Tab &t : m_tabs)
            col->addWidget(t.body);
        connect(m_bar, &ChipRow::picked, this, [this](const QString &id) { select(id); });
        if (!m_tabs.isEmpty())
            select(m_tabs.first().id);
    }

    bool select(const QString &id) {
        QWidget *chosen = nullptr;
        for (const Tab &t : m_tabs)
            if (t.id == id)
                chosen = t.body;
        if (!chosen)
            return false;
        if (m_current == id)
            return true;
        if (!m_current.isEmpty())
            m_offsets[m_current] = m_scroll->verticalScrollBar()->value();
        m_current = id;
        m_active = chosen;
        m_bar->setCurrent(id);
        for (const Tab &t : m_tabs)
            t.body->setVisible(t.body == chosen);
        if (m_scroll->widget()) {
            m_scroll->widget()->layout()->activate();
            m_scroll->widget()->resize(m_scroll->viewport()->width(), m_scroll->widget()->minimumSizeHint().height());
            m_scroll->verticalScrollBar()->setValue(m_offsets.value(id));
            if (changed) changed();
        }
        return true;
    }

    std::function<void()> changed;
    ChipRow *tabs() const { return m_bar; }
    QString current() const { return m_current; }
    QWidget *activeWidget() const { return m_active; }

private:
    ChipRow *m_bar = nullptr;
    QScrollArea *m_scroll = nullptr;
    QList<Tab> m_tabs;
    QHash<QString, int> m_offsets;
    QString m_current;
    QWidget *m_active = nullptr;
};

// A page: a title, a line about it, and its content, scrolling when tall.
QWidget *page(const QString &title, const QString &subtitle, QWidget *content, const QString &note = {}) {
    auto *inner = new QWidget;
    auto *col = new QVBoxLayout(inner);
    col->setContentsMargins(40, 34, 40, 40);
    col->setSpacing(6);
    col->addWidget(new Ink(title, 30, QFont::Bold));
    col->addWidget(new Ink(subtitle, 15, QFont::Normal, Ink::Soft));
    if (!note.isEmpty()) {
        col->addSpacing(2);
        col->addWidget(new Ink(note, 12, QFont::Normal, Ink::Faint));
    }
    col->addSpacing(20);
    col->addWidget(content);
    col->addStretch(1);

    auto *scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(inner);
    scroll->viewport()->setAutoFillBackground(false);
    inner->setAutoFillBackground(false);
    return scroll;
}

QWidget *tabbedPage(const QString &title, const QString &subtitle, const QList<TabDeck::Tab> &tabs, const QString &note = {}) {
    auto *scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto *root = new QWidget;
    auto *layout = new QVBoxLayout(root);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *header = new QVBoxLayout;
    header->setContentsMargins(40, 24, 40, 12);
    header->setSpacing(6);
    header->addWidget(new Ink(title, 28, QFont::Bold));
    header->addWidget(new Ink(subtitle, 14, QFont::Normal, Ink::Soft));
    if (!note.isEmpty())
        header->addWidget(new Ink(note, 12, QFont::Normal, Ink::Faint));
    auto *deck = new TabDeck(tabs, scroll);
    header->addSpacing(6);
    header->addWidget(deck->tabs(), 0, Qt::AlignLeft);
    layout->addLayout(header);
    layout->addWidget(scroll, 1);
    auto *inner = new QWidget;
    auto *col = new QVBoxLayout(inner);
    col->setContentsMargins(40, 8, 40, 40);
    col->addWidget(deck);
    col->addStretch(1);

    scroll->setWidget(inner);
    scroll->viewport()->setAutoFillBackground(false);
    inner->setAutoFillBackground(false);
    return root;
}

QWidget *section(const QString &title, QWidget *body, const QString &detail = {}) {
    auto *card = new Card;
    auto *col = new QVBoxLayout(card);
    col->setContentsMargins(24, 18, 24, 22);
    col->setSpacing(4);
    col->addWidget(new Ink(title.toUpper(), 11, QFont::Bold, Ink::Faint));
    if (!detail.isEmpty())
        col->addWidget(new Ink(detail, 13, QFont::Normal, Ink::Soft));
    col->addSpacing(10);
    col->addWidget(body);
    return card;
}

void bindFold(FoldSwitch *fold, Settings *s, const QString &key) {
    fold->setObjectName(key);
    fold->setChecked(s->boolValue(key));
    QObject::connect(fold, &FoldSwitch::toggled, s, [s, key](bool on) { s->set(key, on); });
    QObject::connect(s, &Settings::changed, fold, [fold, s, key](const QString &k) {
        if (k == key)
            fold->setChecked(s->boolValue(key));
    });
}

void bindDial(Dial *dial, Settings *s, const QString &key, const QString &unit) {
    dial->setObjectName(key);
    for (const Settings::Spec &spec : Settings::specs())
        if (spec.key == key)
            dial->setRange(spec.min, spec.max);
    dial->setUnit(unit);
    dial->setValue(s->intValue(key));
    QObject::connect(dial, &Dial::valueChanged, s, [s, key](int v) { s->set(key, v); });
    QObject::connect(s, &Settings::changed, dial, [dial, s, key](const QString &k) {
        if (k == key)
            dial->setValue(s->intValue(key));
    });
}

void bindPicker(SpecimenPicker *picker, Settings *s, const QString &key) {
    picker->setCurrent(s->text(key));
    QObject::connect(picker, &SpecimenPicker::picked, s, [s, key](const QString &id) { s->set(key, id); });
    QObject::connect(s, &Settings::changed, picker, [picker, s, key](const QString &k) {
        if (k == key)
            picker->setCurrent(s->text(key));
    });
}

void paintFramesMode(QPainter &p, const QRectF &area, bool chosen, const QString &mode) {
    const Style &st = Style::get();
    const QRectF scr = area.adjusted(10, 8, -10, -8);
    const qreal rad = qMin<qreal>(6, qMax<qreal>(3, st.radius() * 0.5));
    p.setPen(QPen(st.line(), 1));
    p.setBrush(Style::mix(st.ground(), st.ink(), 0.04));
    p.drawRoundedRect(scr, rad, rad);

    const QColor fill = chosen ? Style::mix(st.paperHi(), st.accent(), 0.16) : st.paperHi();
    const QColor edge = chosen ? st.accent() : st.line();
    const QRectF inner = scr.adjusted(7, 7, -7, -7);
    if (mode == "floating") {
        // Windows-like overlapping floating windows with titlebars & window buttons.
        const QRectF back(inner.left() + 2, inner.top() + 2, inner.width() * 0.62, inner.height() * 0.68);
        const QRectF front(inner.right() - inner.width() * 0.64, inner.bottom() - inner.height() * 0.72,
                           inner.width() * 0.64, inner.height() * 0.72);
        for (const auto &[win, lit] : QList<QPair<QRectF, bool>>{{back, false}, {front, true}}) {
            st.shadow(p, win, 5, lit ? 0.55 : 0.25);
            p.setPen(QPen(lit ? edge : st.line(), lit ? 1.5 : 1.0));
            p.setBrush(lit ? fill : st.paper());
            p.drawRoundedRect(win, 5, 5);
            // Titlebar strip + 3 tiny window controls on the right.
            const QRectF tb(win.left() + 1, win.top() + 1, win.width() - 2, 11);
            p.setPen(Qt::NoPen);
            p.setBrush(Style::alpha(lit && chosen ? st.accent() : st.ink(), lit ? 0.22 : 0.08));
            p.drawRoundedRect(tb, 4, 4);
            p.setBrush(Style::alpha(lit && chosen ? st.accent() : st.inkSoft(), 0.75));
            for (int i = 0; i < 3; ++i)
                p.drawEllipse(QPointF(tb.right() - 6 - i * 7, tb.center().y()), 1.8, 1.8);
        }
    } else {
        // Classic tiled grid.
        const qreal gap = 5;
        const qreal lw = (inner.width() - gap) * 0.54;
        const QRectF left(inner.left(), inner.top(), lw, inner.height());
        const qreal rh = (inner.height() - gap) / 2;
        const QRectF topRight(inner.left() + lw + gap, inner.top(), inner.width() - lw - gap, rh);
        const QRectF botRight(inner.left() + lw + gap, inner.top() + rh + gap, inner.width() - lw - gap, rh);
        for (const QRectF &tile : {left, topRight, botRight}) {
            p.setPen(QPen(edge, chosen ? 1.4 : 1.0));
            p.setBrush(fill);
            p.drawRoundedRect(tile, 4, 4);
        }
    }
}

void paintBarStyle(QPainter &p, const QRectF &area, bool chosen, const QString &style) {
    // Just the bar's shape: flush and square, an island, or floating free.
    const Style &st = Style::get();
    const qreal thick = qMin(area.height() * 0.22, 26.0);
    const qreal y = area.center().y() - thick / 2;
    QRectF bar;
    if (style == "island")
        bar = QRectF(area.center().x() - area.width() * 0.24, y, area.width() * 0.48, thick);
    else if (style == "floating")
        bar = QRectF(area.left() + area.width() * 0.08, y, area.width() * 0.84, thick);
    else
        bar = QRectF(area.left(), y, area.width(), thick);
    const qreal r = style == "island" ? thick / 2 : style == "floating" ? qMin<qreal>(6, thick / 3) : 0;
    p.setPen(Qt::NoPen);
    if (style != "strip")
        st.shadow(p, bar, r, 0.35);
    p.setBrush(chosen ? st.accent() : Style::mix(st.paperHi(), st.ink(), 0.1));
    p.drawRoundedRect(bar, r, r);
    // Workspaces, a title and the clock.
    const QColor ink = chosen ? st.onAccent() : st.inkSoft();
    const qreal pad = style == "strip" ? thick * 0.6 : thick * 0.5;
    const qreal dot = thick * 0.14;
    p.setBrush(ink);
    for (int i = 0; i < 3; ++i)
        p.drawEllipse(QPointF(bar.left() + pad + i * dot * 3.4, bar.center().y()), dot, dot);
    p.setBrush(Style::alpha(ink, 0.6));
    // An island is too small for a title; the others have one in the middle.
    const qreal lineW = bar.width() * 0.18;
    if (style != "island")
        p.drawRoundedRect(QRectF(bar.center().x() - lineW / 2, bar.center().y() - dot * 0.6, lineW, dot * 1.2), dot * 0.6, dot * 0.6);
    p.drawRoundedRect(QRectF(bar.right() - pad - thick * 0.9, bar.center().y() - dot * 0.6, thick * 0.9, dot * 1.2), dot * 0.6,
                      dot * 0.6);
}

// Where Spotlight opens: hanging from an island bar, or in the middle.
void paintSpotlightPlace(QPainter &p, const QRectF &area, bool chosen, const QString &place) {
    // Just the panel: hanging from the island, or on its own in the middle.
    const Style &st = Style::get();
    const QColor fill = chosen ? st.accent() : Style::mix(st.paperHi(), st.ink(), 0.1);
    p.setPen(Qt::NoPen);
    QRectF panel(0, 0, area.width() * 0.56, area.height() * 0.5);
    if (place == "auto") {
        const qreal thick = area.height() * 0.13;
        const QRectF island(area.center().x() - area.width() * 0.2, area.top() + area.height() * 0.1, area.width() * 0.4, thick);
        panel.moveTopLeft(QPointF(area.center().x() - panel.width() / 2, island.bottom() + 3));
        p.setBrush(Style::mix(st.paperHi(), st.ink(), 0.1));
        p.drawRoundedRect(island, thick / 2, thick / 2);
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(island.left() + island.width() * 0.25, island.center().y(), island.width() * 0.5,
                                 panel.top() - island.center().y() + 4),
                          2, 2);
    } else {
        panel.moveCenter(area.center());
    }
    st.shadow(p, panel, 5, 0.4);
    p.setBrush(fill);
    p.drawRoundedRect(panel, 5, 5);
    p.setBrush(chosen ? Style::alpha(st.onAccent(), 0.9) : st.paperHi());
    p.drawRoundedRect(QRectF(panel.left() + 7, panel.top() + 7, panel.width() - 14, panel.height() * 0.2), 2, 2);
    p.setBrush(chosen ? Style::alpha(st.onAccent(), 0.45) : Style::alpha(st.ink(), 0.25));
    for (int i = 0; i < 3; ++i)
        p.drawRoundedRect(QRectF(panel.left() + 9, panel.top() + panel.height() * (0.4 + i * 0.18), panel.width() * (0.6 - i * 0.12),
                                 panel.height() * 0.08),
                          1, 1);
}


void paintLockStyle(QPainter &p, const QRectF &area, bool chosen, const QString &style) {
    const Style &st = Style::get();
    // The password field over the wallpaper's light, as the lock shows it.
    st.prismLight(p, area);
    const QRectF field(area.center().x() - area.width() * 0.3, area.center().y() - 15, area.width() * 0.6, 30);
    const qreal r = 4;
    const QColor edge = chosen ? st.accent() : st.ink();
    p.setPen(Qt::NoPen);
    if (style == "omarchy") {
        p.setBrush(Style::alpha(st.paper(), 0.8));
        p.drawRoundedRect(field, r, r);
        p.setPen(QPen(edge, 2));
    } else if (style == "glass") {
        p.setBrush(Style::alpha(st.paperHi(), 0.35));
        p.drawRoundedRect(field, r, r);
        p.setPen(QPen(Style::alpha(edge, 0.5), 1));
    } else if (style == "paper") {
        p.setBrush(st.paper());
        p.drawRoundedRect(field, r, r);
        p.setPen(QPen(chosen ? edge : st.inkSoft(), 1));
    } else if (style == "outline") {
        p.setPen(QPen(st.accent(), 3));
    }
    p.setBrush(Qt::NoBrush);
    if (style == "underline") {
        p.setPen(QPen(chosen ? edge : Style::alpha(st.ink(), 0.8), 2));
        p.drawLine(field.bottomLeft(), field.bottomRight());
    } else {
        p.drawRoundedRect(field, r, r);
    }
    // Four dots typed.
    p.setPen(Qt::NoPen);
    p.setBrush(st.ink());
    for (int i = 0; i < 4; ++i)
        p.drawEllipse(QPointF(field.center().x() + (i - 1.5) * 11, field.center().y()), 3, 3);
}

// A small app window in a scheme's colours: a header, a sidebar, a card and
// an accent button.
void paintAppScheme(QPainter &p, const QRectF &area, bool chosen, QColor window, QColor view, QColor ink, QColor accent) {
    const Style &st = Style::get();
    const QRectF w = area.adjusted(area.width() * 0.12, area.height() * 0.14, -area.width() * 0.12, -area.height() * 0.14);
    const qreal r = qMin<qreal>(st.radius(), 6);
    p.setPen(QPen(chosen ? st.accent() : Style::alpha(ink, 0.25), chosen ? 1.5 : 1));
    p.setBrush(window);
    p.drawRoundedRect(w, r, r);
    p.setPen(Qt::NoPen);
    const qreal head = w.height() * 0.2;
    p.setBrush(Style::mix(window, ink, 0.06));
    QPainterPath top;
    top.addRoundedRect(QRectF(w.left(), w.top(), w.width(), head + r), r, r);
    QPainterPath cut;
    cut.addRect(QRectF(w.left(), w.top() + head, w.width(), r));
    p.drawPath(top.subtracted(cut));
    // Three title-bar lines of text, then a sidebar's.
    p.setBrush(Style::alpha(ink, 0.7));
    p.drawRoundedRect(QRectF(w.left() + w.width() * 0.36, w.top() + head / 2 - 2, w.width() * 0.28, 4), 2, 2);
    const QRectF side(w.left(), w.top() + head, w.width() * 0.28, w.height() - head);
    for (int i = 0; i < 3; ++i) {
        p.setBrush(Style::alpha(ink, i == 0 ? 0.0 : 0.45));
        if (i == 0) {
            p.setBrush(Style::alpha(accent, 0.25));
            p.drawRoundedRect(QRectF(side.left() + 5, side.top() + 7, side.width() - 10, 10), 3, 3);
        }
        p.setBrush(Style::alpha(ink, 0.55));
        p.drawRoundedRect(QRectF(side.left() + 9, side.top() + 10 + i * 14, side.width() * 0.5, 4), 2, 2);
    }
    // The content: a card with text, and an accent button.
    const QRectF card(side.right() + 8, side.top() + 8, w.right() - side.right() - 16, w.height() - head - 16);
    p.setBrush(view);
    p.setPen(QPen(Style::alpha(ink, 0.12), 1));
    p.drawRoundedRect(card, qMin<qreal>(r, 4), qMin<qreal>(r, 4));
    p.setPen(Qt::NoPen);
    p.setBrush(Style::alpha(ink, 0.75));
    p.drawRoundedRect(QRectF(card.left() + 8, card.top() + 9, card.width() * 0.55, 4), 2, 2);
    p.setBrush(Style::alpha(ink, 0.4));
    p.drawRoundedRect(QRectF(card.left() + 8, card.top() + 19, card.width() * 0.7, 3), 1.5, 1.5);
    p.setBrush(accent);
    p.drawRoundedRect(QRectF(card.right() - 8 - card.width() * 0.32, card.bottom() - 8 - 11, card.width() * 0.32, 11), 3, 3);
}

void paintBattery(QPainter &p, const QRectF &area, bool chosen, const QString &mode) {
    const Style &st = Style::get();
    const QColor ink = chosen ? st.accent() : st.ink();
    // A battery, and beside it what the wallpaper does: plays, holds, or rests.
    const QRectF cell(area.center().x() - 46, area.center().y() - 14, 34, 28);
    p.setPen(QPen(ink, 2));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(cell, 3, 3);
    p.fillRect(QRectF(cell.right() + 1, cell.center().y() - 5, 3, 10), ink);
    p.fillRect(cell.adjusted(4, 4, -18, -4), ink);
    const QPointF c(area.center().x() + 26, area.center().y());
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    if (mode == "play") {
        QPolygonF tri({c + QPointF(-8, -11), c + QPointF(-8, 11), c + QPointF(11, 0)});
        p.drawPolygon(tri);
    } else if (mode == "pause") {
        p.drawRect(QRectF(c.x() - 9, c.y() - 11, 6, 22));
        p.drawRect(QRectF(c.x() + 3, c.y() - 11, 6, 22));
    } else {
        // A still: a little picture frame.
        p.setPen(QPen(ink, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(c.x() - 12, c.y() - 10, 24, 20));
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawPolygon(QPolygonF({c + QPointF(-10, 8), c + QPointF(-2, -2), c + QPointF(4, 4), c + QPointF(10, 8)}));
    }
}

void paintMotion(QPainter &p, const QRectF &area, bool chosen, const QString &mode) {
    const Style &st = Style::get();
    // A dot's path from left to right: overshooting, gliding, or just there.
    const int n = mode == "off" ? 1 : 7;
    for (int i = 0; i < n; ++i) {
        const qreal t = n == 1 ? 1 : qreal(i) / (n - 1);
        qreal x = t;
        if (mode == "full")
            x = 1 - qCos(t * 4.2) * qExp(-t * 3.2) * (1 - t * 0.2);
        else if (mode == "reduced")
            x = 1 - qPow(1 - t, 3);
        const QPointF c(area.left() + 14 + x * (area.width() - 28), area.center().y() + (mode == "full" ? -qSin(t * 3.14) * 10 : 0));
        QColor col = chosen ? st.accent() : st.ink();
        col.setAlphaF(n == 1 ? 1 : 0.15 + 0.85 * t);
        p.setPen(Qt::NoPen);
        p.setBrush(col);
        p.drawEllipse(c, 6, 6);
    }
}

} // namespace

// The name to greet: the first word of the account's full name, or else
// the login name with a capital. The demo greets a made-up name, so
// screenshots never show the user's.
static QString userName() {
    if (qEnvironmentVariableIsSet("ORIGAMI_DEMO"))
        return QStringLiteral("Sam");
    QString name;
    const passwd *pw = getpwuid(getuid());
    if (pw && pw->pw_gecos)
        name = QString::fromLocal8Bit(pw->pw_gecos).section(',', 0, 0).section(' ', 0, 0).trimmed();
    if (name.isEmpty() && pw && pw->pw_name)
        name = QString::fromLocal8Bit(pw->pw_name);
    if (!name.isEmpty())
        name[0] = name[0].toUpper();
    return name;
}

namespace {
class DesktopPreview final : public QWidget {
public:
    DesktopPreview(Settings *settings, OrigamiClient *client, std::function<void(const QString &)> go)
        : m_settings(settings), m_go(std::move(go)) {
        setMinimumHeight(300);
        setCursor(Qt::PointingHandCursor);
        setMouseTracking(true);
        setObjectName("desktopPreview");
        const auto refresh = [this] { update(); };
        connect(settings, &Settings::changed, this, refresh);
        connect(client, &OrigamiClient::themesChanged, this, refresh);
        connect(client, &OrigamiClient::wallpaperSet, this, refresh);
        connect(&Thumbs::get(), &Thumbs::loaded, this, refresh);
    }

private:
    struct Region {
        QRectF box;
        QString id, label;
    };

    QList<Region> regions() const {
        const int gap = qBound(12, 2 * m_settings->intValue("frames.gapsIn"), 32);
        const int edge = qMin(width() / 10, 20 + m_settings->intValue("frames.gapsOut"));
        const bool island = m_settings->text("bar.style") == "island";
        const QString position = m_settings->text("bar.position");
        const bool vertical = position == "left" || position == "right";
        const int span = vertical ? height() : width();
        const int length = island ? 144 : qBound(160, span * m_settings->intValue("bar.width") / 100, span - 24);
        const int offset = island ? m_settings->intValue("bar.islandOffset") : 50;
        const int start = 12 + (span - 24 - length) * offset / 100;
        const int thickness = qBound(30, m_settings->intValue("bar.thickness"), 44);
        const QRectF bar = vertical
            ? QRectF(position == "left" ? 12 : width() - thickness - 12, start, thickness, length)
            : QRectF(start, position == "bottom" ? height() - thickness - 12 : 12, length, thickness);
        const int left = position == "left" ? thickness + 28 : edge;
        const int right = position == "right" ? thickness + 28 : edge;
        const int top = position == "top" ? thickness + 28 : 20;
        const int bottom = position == "bottom" ? height() - thickness - 28 : height() - 14;
        const qreal w = (width() - left - right - gap) / 2.0;
        const int h = bottom - top - 50;
        const qreal center = (width() + left - right) / 2.0;
        const bool compact = width() - left - right < 390;
        const bool super = m_settings->text("keys.spotlightTap").endsWith("Super_L", Qt::CaseInsensitive);
        const QString hint = super ? Pages::tr("Tap Super to search settings") : Pages::tr("Ctrl + F to search settings");
        return {{bar, "bar", Pages::tr("Bar & Island")},
                {QRectF(left, top, w, h), "glass", Pages::tr("Glass")},
                {QRectF(left + w + gap, top, w, h), "frames", Pages::tr("Windows")},
                {QRectF(center - (compact ? 96 : 190), bottom - 34, 148, 34),
                 "wallpapers", Pages::tr("Wallpapers")},
                {QRectF(center + (compact ? 60 : -32), bottom - 34, compact ? 36 : 222, 34),
                 "search", compact ? QString() : hint}};
    }

    qreal radiusFor(const Region &region) const {
        if (region.id == "bar")
            return qMin(region.box.width(), region.box.height())
                   * m_settings->intValue("bar.roundness") / 200.0;
        if (region.id == "wallpapers" || region.id == "search") return 17;
        return m_settings->intValue("frames.rounding");
    }

    QString target(const QList<Region> &items, QPointF point) const {
        for (const auto &region : items) {
            if (!region.box.contains(point)) continue;
            QPainterPath shape;
            const auto radius = radiusFor(region);
            shape.addRoundedRect(region.box, radius, radius);
            if (shape.contains(point)) return region.id;
        }
        return {};
    }

    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && rect().contains(event->pos())) {
            const auto id = target(regions(), event->position());
            m_go(id.isEmpty() ? QStringLiteral("wallpapers") : id);
        }
    }
    void enterEvent(QEnterEvent *) override { update(); }
    void mouseMoveEvent(QMouseEvent *) override { update(); }
    void leaveEvent(QEvent *) override { update(); }
    void paintEvent(QPaintEvent *) override {
        const auto &st = Style::get();
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 18, 18);
        p.setClipPath(clip);
        QLinearGradient sky(0, 0, width(), height());
        sky.setColorAt(0, st.accent());
        sky.setColorAt(1, st.ground());
        p.fillRect(rect(), sky);
        const auto path = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation)
                          + "/omarchy/current/background";
        const auto image = Thumbs::get().image(QFileInfo(path).canonicalFilePath());
        if (!image.isNull()) {
            const auto scaled = image.size().scaled(size(), Qt::KeepAspectRatioByExpanding);
            p.drawImage(QRect(QPoint((width()-scaled.width())/2, (height()-scaled.height())/2), scaled), image);
        }
        p.setFont(st.font(14, QFont::DemiBold));
        const auto items = regions();
        const auto hovered = underMouse() ? target(items, mapFromGlobal(QCursor::pos())) : QString();
        for (const auto &region : items) {
            const bool bar = region.id == "bar";
            const bool pill = region.id == "wallpapers" || region.id == "search";
            const bool hot = hovered == region.id;
            const qreal radius = radiusFor(region);
            const qreal opacity = region.id == "glass" && m_settings->boolValue("glass.enabled")
                                      ? m_settings->intValue("glass.opacity") / 100.0 : 0.96;
            p.save();
            p.setPen(Qt::NoPen);
            p.setBrush(Style::alpha(Qt::black, 0.12));
            p.drawRoundedRect(region.box.translated(0, 3), radius, radius);
            p.setBrush(Style::alpha(st.paper(), opacity));
            const int border = bar || pill ? 1 : qMax(1, m_settings->intValue("frames.border"));
            p.setPen(QPen(hot ? st.accent() : st.line(), hot ? qMax(2, border) : border));
            p.drawRoundedRect(region.box, radius, radius);
            p.translate(region.box.center());
            if (bar) {
                if (region.box.width() < region.box.height()) p.rotate(-90);
                const qreal end = qMax(region.box.width(), region.box.height()) / 2 - 18;
                if (end > 90) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(st.accent());
                    p.drawRoundedRect(QRectF(-end, -3, 16, 6), 3, 3);
                    p.setBrush(st.inkFaint());
                    for (int i : {24, 34}) p.drawEllipse(QPointF(-end + i, 0), 3, 3);
                    p.setBrush(st.ink());
                    for (int i = 0; i < 4; ++i)
                        p.drawRoundedRect(QRectF(end - 21 + i * 6, 2 - i * 3, 4, 4 + i * 3), 2, 2);
                }
            } else if (region.id == "search") {
                p.setFont(st.font(13, QFont::DemiBold));
                Rail::glyph(p, "spotlight", QRectF(8 - region.box.width()/2, -10, 20, 20), st.accent());
                p.translate(12, 0);
            } else if (pill) {
                Rail::glyph(p, region.id, QRectF(-58, -10, 20, 20), st.accent());
                p.translate(12, 0);
            } else {
                const qreal x = region.box.width() / 2;
                const qreal y = -region.box.height() / 2;
                p.setPen(st.line());
                p.drawLine(QPointF(-x + 1, y + 30), QPointF(x - 1, y + 30));
                p.setPen(Qt::NoPen);
                for (int i = 0; i < 3; ++i) {
                    p.setBrush(i == 0 ? st.accent() : st.inkFaint());
                    p.drawEllipse(QPointF(-x + 20 + 12 * i, y + 16), 3.5, 3.5);
                }
                Rail::glyph(p, region.id, QRectF(-18, -20, 36, 36), st.accent());
                p.translate(0, 32);
            }
            p.setPen(st.ink());
            p.drawText(QRectF(-110, -14, 220, 28), Qt::AlignCenter, region.label);
            p.restore();
        }
    }

    Settings *m_settings;
    std::function<void(const QString &)> m_go;
};
}

QWidget *Pages::home(Settings *s, OrigamiClient *client, const std::function<void(const QString &)> &go) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    // Up time beside the theme being worn.
    auto *top = new QHBoxLayout;
    top->setSpacing(14);
    auto *upCard = new Card;
    auto *upCol = new QVBoxLayout(upCard);
    upCol->setContentsMargins(18, 18, 18, 16);
    upCol->addWidget(new UptimeClock(client));
    top->addWidget(upCard, 2);
    auto *nowCard = new Card;
    auto *nowCol = new QVBoxLayout(nowCard);
    nowCol->setContentsMargins(24, 18, 24, 16);
    auto *now = new ThemeNow(client);
    QObject::connect(now, &ThemeNow::browse, now, [go] { go("themes"); });
    nowCol->addWidget(now);
    top->addWidget(nowCard, 3);
    col->addLayout(top);

    col->addWidget(new DesktopPreview(s, client, go));
    auto *recent = new Ink({}, 14, QFont::DemiBold, Ink::Soft);
    recent->setTextFormat(Qt::PlainText);
    recent->setWordWrap(true);
    recent->hide();
    col->addWidget(recent);
    QObject::connect(s, &Settings::changed, recent, [s, recent, keys = QStringList{}](const QString &key) mutable {
        keys.removeAll(key);
        keys.prepend(key);
        keys = keys.mid(0, 3);
        QStringList changes;
        for (const auto &k : keys)
            changes.append(s->describe(k));
        recent->setText(Pages::tr("Recently changed") + "   ·   " + changes.join("   ·   "));
        recent->show();
    });

    // An old Omagami setup, offered once, until it's brought over.
    auto *omagami = new Card;
    auto *omRow = new QHBoxLayout(omagami);
    omRow->setContentsMargins(18, 14, 18, 14);
    omRow->setSpacing(16);
    auto *omText = new QVBoxLayout;
    omText->setSpacing(4);
    omText->addWidget(new Ink(tr("Your Omagami setup can come along"), 14, QFont::DemiBold));
    auto *omAbout = new Ink(tr("Glass, frost, corners, borders and Spotlight's prefixes, from your old Omagami. "
                               "Anything you've already set in Origami stays as it is, and Omagami's own files "
                               "aren't touched."),
                            13, QFont::Normal, Ink::Soft);
    omAbout->setWordWrap(true);
    omText->addWidget(omAbout);
    omRow->addLayout(omText, 1);
    auto *omGo = new PaperButton(tr("Bring it over"), true, omagami);
    omGo->setObjectName("bringOmagami");
    omRow->addWidget(omGo, 0, Qt::AlignVCenter);
    omagami->setVisible(client->omagamiPending());
    QObject::connect(client, &OrigamiClient::omagamiPendingChanged, omagami,
                     [omagami, client] { omagami->setVisible(client->omagamiPending()); });
    QObject::connect(omGo, &PaperButton::clicked, client, [client] { client->migrateOmagami(); });
    QObject::connect(client, &OrigamiClient::omagamiMigrated, omAbout,
                     [omAbout](bool ok, const QStringList &, const QString &error) {
                         if (!ok)
                             omAbout->setText(QObject::tr("It couldn't be brought over: %1").arg(error));
                     });
    col->addWidget(omagami);

    // A tile for each part of Origami, saying how it is.
    auto *tiles = new QuickTiles(client);
    tiles->setAccessibleName(tr("Jump to"));
    QObject::connect(tiles, &QuickTiles::chosen, tiles, go);
    col->addWidget(tiles);

    const int hour = QTime::currentTime().hour();
    const QString name = userName();
    QString hello;
    if (name.isEmpty())
        hello = hour < 5 ? tr("Up late?") : hour < 7 ? tr("Up early?") : hour < 12 ? tr("Good morning!") : hour < 18 ? tr("Good afternoon!") : tr("Good evening!");
    else
        hello = (hour < 5 ? tr("Up late, %1?") : hour < 7 ? tr("Up early, %1?") : hour < 12 ? tr("Good morning, %1!") : hour < 18 ? tr("Good afternoon, %1!") : tr("Good evening, %1!"))
                    .arg(name);
    return page(hello, tr("Select the background, bar or a window to customise it."), body);
}

namespace {
QWidget *themesTabBody(OrigamiClient *client) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);
    auto *shelf = new ThemeShelf(client);
    col->addWidget(section(Pages::tr("Installed themes"), shelf,
                           Pages::tr("Select a theme to apply it. Press Ctrl + Z to restore the previous theme.")));
    return body;
}

QWidget *browseThemes(Settings *s, const std::function<void(const QString &, bool)> &say, OrigamiClient *client) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    auto *more = new QWidget;
    auto *moreCol = new QVBoxLayout(more);
    moreCol->setContentsMargins(0, 0, 0, 0);
    moreCol->setSpacing(12);
    auto *palettes = new FoldRow(Pages::tr("Palettes too (Advanced)"),
                                 Pages::tr("Browse Tinted Theming's base16 schemes and Noctalia's community palettes beside the "
                                           "catalog. Each one you pick becomes an Omarchy theme of yours, crediting where it came from."));
    palettes->setObjectName("palettesRow");
    bindFold(palettes->fold(), s, "themes.palettes");
    moreCol->addWidget(palettes);
    auto *catalog = new ThemeCatalog(client);
    QObject::connect(catalog, &ThemeCatalog::said, catalog, say);
    moreCol->addWidget(catalog);
    catalog->setSourcesShown(s->boolValue("themes.palettes"));
    QObject::connect(s, &Settings::changed, catalog, [catalog, s](const QString &k) {
        if (k == "themes.palettes")
            catalog->setSourcesShown(s->boolValue("themes.palettes"));
    });
    col->addWidget(section(Pages::tr("Community themes"), more, Pages::tr("Choose a theme from omarchytheme.com to install it.")));
    return body;
}

QWidget *themeOptions(Settings *s, OrigamiClient *client) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->addWidget(moduleRow(client, "origami.flyout", Pages::tr("Flyout picker on Super + P"),
                             Pages::tr("Pick a theme or a downloaded wallpaper from a strip along the bottom of the screen, "
                                       "without opening Origami. Its key is added only while it's on.")));
    col->addWidget(section(Pages::tr("Day and night"), new DayAndNight(s, client)));
    return body;
}

QWidget *coloursTabBody(Settings *s, OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);
    col->addWidget(Pages::appColours(s, client));
    auto *around = new AroundTheme(client);
    QObject::connect(around, &AroundTheme::said, around, say);
    col->addWidget(section(Pages::tr("Fonts and icons"), around,
                           Pages::tr("Omarchy's monospace font and app icons, kept when the theme changes.")));
    return body;
}

QWidget *barTabBody(Settings *s, OrigamiClient *client, QVBoxLayout *widgets, QVBoxLayout *behaviour) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    // The bar module itself: on puts Origami's bar on the desktop.
    col->addWidget(moduleRow(client, "origami.bar", Pages::tr("Origami's bar"),
                             Pages::tr("On Omarchy, keep your widgets, menus and shortcuts. Drag widgets to reorder them.")));

    auto *style = new SpecimenPicker;
    style->setAccessibleName(Pages::tr("Bar style"));
    style->setMinimumHeight(170);
    style->setOptions({{"strip", Pages::tr("Strip"), [](QPainter &p, const QRectF &r, bool c) { paintBarStyle(p, r, c, "strip"); }},
                       {"island", Pages::tr("Island"), [](QPainter &p, const QRectF &r, bool c) { paintBarStyle(p, r, c, "island"); }},
                       {"floating", Pages::tr("Floating"), [](QPainter &p, const QRectF &r, bool c) { paintBarStyle(p, r, c, "floating"); }}});
    bindPicker(style, s, "bar.style");
    col->addWidget(section(Pages::tr("Style"), style, Pages::tr("Pick the bar's shape.")));

    auto *placer = new BarPlacer;
    placer->setAccessibleName(Pages::tr("Bar position"));
    placer->setMinimumHeight(240);
    placer->setEdge(s->text("bar.position"));
    placer->setBarStyle(s->text("bar.style"));
    placer->setBarWidth(s->intValue("bar.width"));
    placer->setBarThickness(s->intValue("bar.thickness"));
    placer->setIslandOffset(s->intValue("bar.islandOffset"));
    QObject::connect(placer, &BarPlacer::placed, s, [s](const QString &edge) { s->set("bar.position", edge); });
    QObject::connect(placer, &BarPlacer::islandOffsetChanged, s, [s](int off) { s->set("bar.islandOffset", off); });
    QObject::connect(s, &Settings::changed, placer, [placer, s](const QString &k) {
        if (k == "bar.position")
            placer->setEdge(s->text(k));
        if (k == "bar.style")
            placer->setBarStyle(s->text(k));
        if (k == "bar.width")
            placer->setBarWidth(s->intValue(k));
        if (k == "bar.thickness")
            placer->setBarThickness(s->intValue(k));
        if (k == "bar.islandOffset")
            placer->setIslandOffset(s->intValue(k));
    });
    col->addWidget(section(Pages::tr("Position"), placer,
                           Pages::tr("Grab the bar and drop it on any edge, or drag empty space and edges directly on your desktop bar (double-click an edge grip to reset).")));

    auto *autohide = new FoldRow(Pages::tr("Tuck the bar away"), Pages::tr("It slides out of sight until the pointer reaches its edge."));
    bindFold(autohide->fold(), s, "bar.autohide");
    behaviour->addWidget(autohide);

    // Geometry & behavior controls shared across Omarchy's native bar and the standalone bar.
    auto *tune = new QWidget;
    auto *tuneCol = new QVBoxLayout(tune);
    tuneCol->setContentsMargins(0, 0, 0, 0);
    tuneCol->setSpacing(10);

    auto *dials = new QHBoxLayout;
    dials->setSpacing(20);
    auto *widthDial = new DialCard(Pages::tr("Bar length"));
    bindDial(widthDial->dial(), s, "bar.width", QStringLiteral("%"));
    auto *thickDial = new DialCard(Pages::tr("Bar size"));
    bindDial(thickDial->dial(), s, "bar.thickness", QStringLiteral(" px"));
    auto *islandPosDial = new DialCard(Pages::tr("Island position"));
    bindDial(islandPosDial->dial(), s, "bar.islandOffset", QStringLiteral("%"));
    dials->addWidget(widthDial, 1);
    dials->addWidget(thickDial, 1);
    dials->addWidget(islandPosDial, 1);
    tuneCol->addLayout(dials);

    auto *dials2Row = new QWidget;
    auto *dials2 = new QHBoxLayout(dials2Row);
    dials2->setContentsMargins(0, 0, 0, 0);
    dials2->setSpacing(20);
    auto *gapDial = new DialCard(Pages::tr("Edge gap"));
    bindDial(gapDial->dial(), s, "bar.gap", QStringLiteral(" px"));
    auto *roundDial = new DialCard(Pages::tr("Corner roundness"));
    bindDial(roundDial->dial(), s, "bar.roundness", QStringLiteral("%"));
    dials2->addWidget(gapDial, 1);
    dials2->addWidget(roundDial, 1);
    tuneCol->addWidget(dials2Row);

    auto *islandCurveRow = new QWidget;
    auto *islandCurves = new QHBoxLayout(islandCurveRow);
    islandCurves->setContentsMargins(0, 0, 0, 0);
    islandCurves->setSpacing(20);
    auto *islandGapDial = new DialCard(Pages::tr("Edge gap"));
    bindDial(islandGapDial->dial(), s, "bar.gap", QStringLiteral(" px"));
    auto *islandRadDial = new DialCard(Pages::tr("Island corners"));
    bindDial(islandRadDial->dial(), s, "bar.islandRadius", QStringLiteral(" px"));
    islandCurves->addWidget(islandGapDial, 1);
    islandCurves->addWidget(islandRadDial, 1);
    tuneCol->addWidget(islandCurveRow);

    auto *actionCard = new Card;
    auto *actionRow = new QHBoxLayout(actionCard);
    actionRow->setContentsMargins(20, 14, 16, 16);
    actionRow->setSpacing(12);
    auto *actionWords = new QVBoxLayout;
    actionWords->setSpacing(2);
    actionWords->addWidget(new Ink(Pages::tr("Island behaviour"), 14, QFont::DemiBold));
    actionWords->addWidget(new Ink(Pages::tr("Choose whether the Island hides at the edge, opens on hover, or opens on click."), 12, QFont::Normal, Ink::Soft));
    actionRow->addLayout(actionWords, 1);
    auto *actionChips = new ChipRow(actionCard);
    actionChips->setAccessibleName(Pages::tr("Island behaviour"));
    actionChips->setChips({{"click", Pages::tr("Show on click")}, {"hover", Pages::tr("Show on hover")}, {"hide", Pages::tr("Hide")}});
    actionChips->setCurrent(s->text("bar.islandAction"));
    QObject::connect(actionChips, &ChipRow::picked, s, [s](const QString &v) { s->set("bar.islandAction", v); });
    QObject::connect(s, &Settings::changed, actionChips, [actionChips, s](const QString &k) {
        if (k == "bar.islandAction")
            actionChips->setCurrent(s->text(k));
    });
    actionRow->addWidget(actionChips, 0, Qt::AlignVCenter);
    behaviour->addWidget(actionCard);

    auto *activities = new FoldRow(Pages::tr("Island live activities"),
                                   Pages::tr("Show compact album art, equalizer, volume and now-playing banners right inside the floating island."));
    bindFold(activities->fold(), s, "bar.islandActivities");
    widgets->addWidget(activities);

    auto *clock24 = new FoldRow(Pages::tr("24-hour clock"),
                                Pages::tr("Use 24-hour time on the bar and Island pill instead of AM/PM."));
    bindFold(clock24->fold(), s, "bar.clock24h");
    widgets->addWidget(clock24);

    auto *showTitle = new FoldRow(Pages::tr("Focused window title"),
                                  Pages::tr("Show the active window title on Origami's standalone bar."));
    bindFold(showTitle->fold(), s, "bar.showTitle");
    widgets->addWidget(showTitle);

    const auto syncBarOptions = [s, widthDial, dials2Row, islandPosDial, islandCurveRow, actionCard, activities] {
        const QString st = s->text("bar.style");
        widthDial->setVisible(st == "floating");
        dials2Row->setVisible(st == "floating");
        islandPosDial->setVisible(st == "island");
        islandCurveRow->setVisible(st == "island");
        actionCard->setVisible(st == "island");
        activities->setVisible(st == "island");
    };
    syncBarOptions();
    QObject::connect(s, &Settings::changed, tune, [syncBarOptions](const QString &k) {
        if (k == "bar.style")
            syncBarOptions();
    });
    col->addWidget(section(Pages::tr("Bar details"), tune,
                           Pages::tr("Drag any edge directly on the live bar to resize thickness or length, drag empty space to move edges, or scroll the Island to switch workspaces.")));
    return body;
}

QWidget *spotlightTabBody(Settings *s, OrigamiClient *client, const std::function<void()> &tryIt) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    // The module: Spotlight waiting in the background, on its key.
    col->addWidget(moduleRow(client, "origami.spotlight", Pages::tr("Spotlight on Super, or Super + Period"),
                             Pages::tr("Search from anywhere: tap the left Super key on its own, or press Super + Period. The keys are "
                                       "added while Spotlight runs and never written into Hyprland's files; a key something else "
                                       "already uses is left alone.")));

    auto *tryRow = new QWidget;
    auto *tr_ = new QHBoxLayout(tryRow);
    tr_->setContentsMargins(0, 0, 0, 0);
    auto *tryButton = new PaperButton(Pages::tr("Try it here"), true);
    QObject::connect(tryButton, &PaperButton::clicked, tryRow, tryIt);
    tr_->addWidget(tryButton);
    tr_->addSpacing(12);
    tr_->addWidget(new Ink(Pages::tr("or press Ctrl + K anywhere in Origami. Type to find apps, open frames, themes and Origami's "
                                     "pages; a sum is answered as you type it."),
                           13, QFont::Normal, Ink::Soft),
                   1);
    col->addWidget(section(Pages::tr("Search"), tryRow));

    auto *keys = new PrefixKeys(s, {{"spotlight.prefix.commands", Pages::tr("Omarchy")},
                                    {"spotlight.prefix.files", Pages::tr("Files")},
                                    {"spotlight.prefix.calc", Pages::tr("Sums")},
                                    {"spotlight.prefix.themes", Pages::tr("Themes")},
                                    {"spotlight.prefix.frames", Pages::tr("Frames")}});
    keys->setAccessibleName(Pages::tr("Spotlight prefixes"));
    col->addWidget(section(Pages::tr("Prefixes"), keys,
                           Pages::tr("Start a search with one of these to look for just that. Click a key, then type the symbol "
                                     "you want on it. Tab in Spotlight steps through them.")));

    auto *place = new SpecimenPicker;
    place->setAccessibleName(Pages::tr("Where Spotlight opens"));
    place->setMinimumHeight(170);
    place->setOptions({{"auto", Pages::tr("From the island"), [](QPainter &p, const QRectF &r, bool c) { paintSpotlightPlace(p, r, c, "auto"); }},
                       {"centre", Pages::tr("In the middle"), [](QPainter &p, const QRectF &r, bool c) { paintSpotlightPlace(p, r, c, "centre"); }}});
    bindPicker(place, s, "spotlight.place");
    col->addWidget(section(Pages::tr("Where it opens"), place,
                           Pages::tr("With Origami's bar as an island at the top, Spotlight can drop out of it. Otherwise it opens in the middle.")));
    return body;
}

QWidget *framesTabBody(Settings *s, OrigamiClient *client, const std::function<void(const QString &, bool)> &say, QVBoxLayout *snapping) {
    auto *body = new QWidget;
    // Scroll the page instead of compressing neighbouring cards during the reveal.
    body->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    col->addWidget(moduleRow(client, "origami.frames", Pages::tr("Frames on your desktop"),
                             Pages::tr("Use these gaps, corners and borders. Turning it off puts back Omarchy's own.")));
    snapping->addWidget(moduleRow(client, "origami.organiser", Pages::tr("Frame organiser on Super + Ctrl + Alt + arrows"),
                             Pages::tr("Snap the focused frame to half the display, then a quarter, or all of it. Down from "
                                       "the whole display puts it back in the middle; Super + T tiles it again. Super + Z "
                                       "shows snap layouts, then offers your other frames to fill the rest; G there puts "
                                       "the frames you last snapped together back together. On niri the arrows "
                                       "make the focused column narrower, wider, the whole display or half of it.")));

    // Windows-like Floating-First vs Tiling desktop mode (Omagami-inspired)
    auto *modeWrap = new QWidget;
    auto *modeCol = new QVBoxLayout(modeWrap);
    modeCol->setContentsMargins(0, 0, 0, 0);
    modeCol->setSpacing(10);

    auto *modePicker = new SpecimenPicker;
    modePicker->setAccessibleName(Pages::tr("Window mode"));
    modePicker->setMinimumHeight(170);
    modePicker->setOptions({
        {"tiling", Pages::tr("Tiling"), [](QPainter &p, const QRectF &r, bool c) { paintFramesMode(p, r, c, "tiling"); }},
        {"floating", Pages::tr("Floating first"), [](QPainter &p, const QRectF &r, bool c) { paintFramesMode(p, r, c, "floating"); }},
    });
    bindPicker(modePicker, s, "frames.mode");
    modeCol->addWidget(modePicker);

    auto *edgeSnap = new FoldRow(Pages::tr("Drag to snap"),
                                 Pages::tr("Drop at either side for half the screen, a corner for a quarter, or the top to fill. Nearby windows also snap together."));
    bindFold(edgeSnap->fold(), s, "frames.edgeSnap");
    snapping->addWidget(edgeSnap);

    auto *floatBars = new FoldRow(Pages::tr("Titlebar double-click & smooth snap motion"),
                                  Pages::tr("Double-click floating titlebars to maximize or restore, with smooth Omagami-style snap motion and stable cursor."));
    bindFold(floatBars->fold(), s, "frames.floatingTitlebars");
    modeCol->addWidget(floatBars);

    const auto syncFloatOpts = [s, edgeSnap, floatBars] {
        const bool fl = s->text("frames.mode") == "floating";
        edgeSnap->setVisible(fl);
        floatBars->setVisible(fl);
    };
    syncFloatOpts();
    QObject::connect(s, &Settings::changed, modeWrap, [syncFloatOpts](const QString &k) {
        if (k == "frames.mode")
            syncFloatOpts();
    });
    col->addWidget(section(Pages::tr("Window mode"), modeWrap,
                           Pages::tr("Float new windows by default like Windows with titlebars and magnetic snapping, or tile them automatically. Pair Floating first with Frame organiser (Super + Z) for snap zones.")));

    auto *stageCard = new QWidget;
    auto *row = new QHBoxLayout(stageCard);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(18);
    auto *stage = new Stage;
    stage->setMinimumHeight(260);
    row->addWidget(stage, 3);
    auto *sliders = new QVBoxLayout;
    sliders->setSpacing(10);
    struct D {
        const char *key;
        QString title;
    };
    const QList<D> list = {{"frames.gapsIn", Pages::tr("Between")}, {"frames.gapsOut", Pages::tr("Edges")},
                           {"frames.rounding", Pages::tr("Corners")}, {"frames.border", Pages::tr("Border")}};
    for (const auto &item : list) {
        auto *d = new DialCard(item.title);
        bindDial(d->dial(), s, item.key, QStringLiteral(" ") + Pages::tr("px"));
        sliders->addWidget(d);
    }
    sliders->addStretch();
    row->addLayout(sliders, 2);

    // The stage and the sliders are two views of the same settings.
    stage->setGapsIn(s->intValue("frames.gapsIn"));
    stage->setGapsOut(s->intValue("frames.gapsOut"));
    stage->setRounding(s->intValue("frames.rounding"));
    stage->setBorder(s->intValue("frames.border"));
    QObject::connect(stage, &Stage::gapsInChanged, s, [s](int v) { s->set("frames.gapsIn", v); });
    QObject::connect(stage, &Stage::gapsOutChanged, s, [s](int v) { s->set("frames.gapsOut", v); });
    QObject::connect(stage, &Stage::roundingChanged, s, [s](int v) { s->set("frames.rounding", v); });
    QObject::connect(s, &Settings::changed, stage, [stage, s](const QString &k) {
        if (k == "frames.gapsIn")
            stage->setGapsIn(s->intValue(k));
        else if (k == "frames.gapsOut")
            stage->setGapsOut(s->intValue(k));
        else if (k == "frames.rounding")
            stage->setRounding(s->intValue(k));
        else if (k == "frames.border")
            stage->setBorder(s->intValue(k));
    });
    col->addWidget(section(Pages::tr("Layout"), stageCard, Pages::tr("Drag the gaps and corners right on the picture, or adjust the sliders.")));

    auto *own = new OwnLayouts(client);
    own->setObjectName(QStringLiteral("ownLayouts"));
    QObject::connect(own, &OwnLayouts::said, own, say);
    snapping->addWidget(own);
    return body;
}

class GlassSlider final : public QSlider {
public:
    GlassSlider() : QSlider(Qt::Horizontal) {
        setFixedHeight(26);
        setCursor(Qt::PointingHandCursor);
        setMouseTracking(true);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        const Style &st = Style::get();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setOpacity(isEnabled() ? 1.0 : 0.42);
        const qreal y = height() / 2.0;
        const int pad = 10;
        const int x = pad + QStyle::sliderPositionFromValue(minimum(), maximum(), value(), width() - pad * 2,
                                                            layoutDirection() == Qt::RightToLeft);
        p.setPen(QPen(Style::alpha(st.ink(), st.light() ? 0.16 : 0.21), 5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(pad, y), QPointF(width() - pad, y));
        p.setPen(QPen(st.accent(), 5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(layoutDirection() == Qt::RightToLeft ? width() - pad : pad, y), QPointF(x, y));
        if (m_hovered || isSliderDown()) {
            p.setPen(Qt::NoPen);
            p.setBrush(Style::alpha(st.accent(), 0.20));
            p.drawEllipse(QPointF(x, y), 12.0, 12.0);
        }
        const qreal r = isSliderDown() ? 7.5 : (m_hovered ? 8.2 : 7.5);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, st.light() ? 32 : 70));
        p.drawEllipse(QPointF(x, y + 1.0), r, r);
        p.setPen(QPen(st.ground(), 2.0));
        p.setBrush(st.accent());
        p.drawEllipse(QPointF(x, y), r, r);
        if (hasFocus()) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(st.ink(), 1.25));
            p.drawEllipse(QPointF(x, y), r + 2.5, r + 2.5);
        }
    }
    void enterEvent(QEnterEvent *) override { m_hovered = true; update(); }
    void leaveEvent(QEvent *) override { m_hovered = false; update(); }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton) return;
        setSliderDown(true);
        mouseMoveEvent(e);
        update();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (isSliderDown())
            setValue(QStyle::sliderValueFromPosition(minimum(), maximum(), qRound(e->position().x()) - 10,
                                                      width() - 20, layoutDirection() == Qt::RightToLeft));
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton) {
            mouseMoveEvent(e);
            setSliderDown(false);
            update();
        }
    }
    void wheelEvent(QWheelEvent *e) override {
        if (hasFocus()) QSlider::wheelEvent(e);
        else e->ignore();
    }

private:
    bool m_hovered = false;
};

QWidget *glassTabBody(Settings *s, OrigamiClient *client, const std::function<void(const QString &, bool)> &say, QVBoxLayout *exceptions) {
    auto *body = new QWidget;
    // Let the page scroll before any of the glass controls are compressed.
    body->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    // Master switches: window glass module and live transparency toggle.
    auto *switches = new QHBoxLayout;
    switches->setSpacing(12);
    switches->addWidget(moduleRow(client, "origami.glass", Pages::tr("Window effects"),
                                  Pages::tr("Apply live glass across Origami and desktop windows.")),
                        1);
    auto *on = new FoldRow(Pages::tr("Transparency"), Pages::tr("Pause or resume translucent surfaces."));
    bindFold(on->fold(), s, "glass.enabled");
    switches->addWidget(on, 1);
    col->addLayout(switches);

    // Unified Style & Tuning card.
    auto *appearance = new QWidget;
    auto *appCol = new QVBoxLayout(appearance);
    appCol->setContentsMargins(0, 0, 0, 0);
    appCol->setSpacing(14);

    auto *toolbar = new QHBoxLayout;
    toolbar->setSpacing(10);
    auto *style = new ChipRow;
    style->setObjectName("glassStyle");
    style->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    style->setAccessibleName(Pages::tr("Glass style"));
    style->setChips({{"frosted", Pages::tr("Frosted")}, {"liquid", Pages::tr("Liquid")}, {"clear", Pages::tr("Clear")}});
    QObject::connect(style, &ChipRow::picked, s, [s](const QString &id) {
        s->set("glass.style", id);
        s->flush();
    });
    toolbar->addWidget(style);
    toolbar->addStretch();

    auto *presets = new ChipRow;
    presets->setObjectName("glassPresets");
    presets->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    presets->setAccessibleName(Pages::tr("Liquid presets"));
    presets->setChips({{"liquid", Pages::tr("Default")}, {"crystal", Pages::tr("Crystal")}, {"tinted", Pages::tr("Tinted")}});
    QObject::connect(presets, &ChipRow::picked, body, [s](const QString &id) {
        s->set("glass.style", "liquid");
        if (id == "liquid") {
            s->set("glass.opacity", 86);
            s->set("glass.blur", 14);
            s->set("glass.refraction", 45);
            s->set("glass.highlights", 60);
            s->set("glass.dispersion", 15);
            s->set("glass.depth", 12);
            s->set("glass.tint", 28);
            s->set("glass.adaptiveFrost", true);
        } else if (id == "crystal") {
            s->set("glass.opacity", 80);
            s->set("glass.blur", 8);
            s->set("glass.refraction", 60);
            s->set("glass.highlights", 75);
            s->set("glass.dispersion", 25);
            s->set("glass.depth", 14);
            s->set("glass.tint", 16);
            s->set("glass.adaptiveFrost", true);
        } else if (id == "tinted") {
            s->set("glass.opacity", 90);
            s->set("glass.blur", 20);
            s->set("glass.refraction", 30);
            s->set("glass.highlights", 45);
            s->set("glass.dispersion", 10);
            s->set("glass.depth", 10);
            s->set("glass.tint", 48);
            s->set("glass.adaptiveFrost", true);
        }
        s->flush();
    });
    auto *reset = new PaperButton(Pages::tr("Reset"), false, appearance);
    QObject::connect(reset, &PaperButton::clicked, body, [=] {
        for (const auto &spec : Settings::specs())
            if (auto *bar = body->findChild<QSlider *>(spec.key); bar && bar->isVisible())
                bar->setValue(spec.fallback.toInt());
        s->flush();
    });
    toolbar->addWidget(reset);
    appCol->addLayout(toolbar);

    auto *preview = new GlassPreview;
    preview->setMinimumHeight(190);
    appCol->addWidget(preview);

    auto *hint = new Ink({}, 12, QFont::Normal, Ink::Soft);
    hint->setWordWrap(true);
    appCol->addWidget(hint);

    const auto makeSlider = [s, client](const QString &key, const QString &name, const QString &unit) {
        auto *box = new QWidget;
        auto *layout = new QVBoxLayout(box);
        layout->setContentsMargins(2, 2, 2, 2);
        layout->setSpacing(4);
        auto *labels = new QHBoxLayout;
        labels->setContentsMargins(0, 0, 0, 0);
        labels->addWidget(new Ink(name, 13, QFont::DemiBold));
        labels->addStretch();
        auto *value = new Ink({}, 13, QFont::DemiBold, Ink::Soft);
        labels->addWidget(value);
        layout->addLayout(labels);
        auto *bar = new GlassSlider;
        bar->setObjectName(key);
        bar->setAccessibleName(name);
        bar->setMinimumWidth(140);
        bar->setFocusPolicy(Qt::StrongFocus);
        for (const auto &spec : Settings::specs())
            if (spec.key == key)
                bar->setRange(spec.min, spec.max);
        const auto sync = [=] {
            QSignalBlocker block(bar);
            bar->setValue(s->intValue(key));
            value->setText(QString::number(bar->value()) + unit);
        };
        sync();
        QObject::connect(s, &Settings::changed, bar, [=](const QString &k) { if (key == k) sync(); });
        // The local preview follows every tick. Sample the compositor at most
        // once per 40 ms and commit the exact final position on release.
        auto *live = new QTimer(bar);
        live->setSingleShot(true);
        live->setInterval(40);
        const auto sample = [=] {
            if (s->text("glass.style") == "liquid" && s->boolValue("glass.enabled"))
                client->previewGlass(key, bar->value());
        };
        QObject::connect(live, &QTimer::timeout, bar, sample);
        QObject::connect(bar, &QSlider::valueChanged, s, [=](int v) {
            s->set(key, v);
            if (bar->isSliderDown() && !live->isActive())
                live->start();
        });
        QObject::connect(bar, &QSlider::sliderReleased, s, [=] {
            if (live->isActive()) {
                live->stop();
                sample();
            }
            s->flush();
        });
        layout->addWidget(bar);
        return box;
    };

    // Core sliders: clean 2-column row.
    auto *coreRow = new QHBoxLayout;
    coreRow->setSpacing(20);
    coreRow->addWidget(makeSlider("glass.opacity", Pages::tr("Opacity"), "%"), 1);
    auto *blur = makeSlider("glass.blur", Pages::tr("Blur"), {});
    coreRow->addWidget(blur, 1);
    appCol->addLayout(coreRow);

    // Liquid optics group: shown cleanly only when Liquid style is active.
    auto *liquidGroup = new QWidget;
    auto *liquidCol = new QVBoxLayout(liquidGroup);
    liquidCol->setContentsMargins(0, 6, 0, 0);
    liquidCol->setSpacing(10);
    auto *optics = new QHBoxLayout;
    optics->addWidget(new Ink(Pages::tr("Liquid optics").toUpper(), 11, QFont::Bold, Ink::Faint));
    optics->addStretch();
    optics->addWidget(presets);
    liquidCol->addLayout(optics);

    auto *liquidGrid = new QGridLayout;
    liquidGrid->setContentsMargins(0, 0, 0, 0);
    liquidGrid->setHorizontalSpacing(20);
    liquidGrid->setVerticalSpacing(10);
    auto *bend = makeSlider("glass.refraction", Pages::tr("Refraction"), "%");
    auto *shine = makeSlider("glass.highlights", Pages::tr("Highlights"), "%");
    auto *disp = makeSlider("glass.dispersion", Pages::tr("Dispersion"), "%");
    auto *depth = makeSlider("glass.depth", Pages::tr("Rim depth"), " px");
    auto *tint = makeSlider("glass.tint", Pages::tr("Glass tint"), "%");
    liquidGrid->addWidget(bend, 0, 0);
    liquidGrid->addWidget(shine, 0, 1);
    liquidGrid->addWidget(disp, 1, 0);
    liquidGrid->addWidget(depth, 1, 1);
    liquidGrid->addWidget(tint, 2, 0);
    liquidCol->addLayout(liquidGrid);

    auto *adaptiveFrost = new FoldRow(Pages::tr("Adaptive frost"),
                                      Pages::tr("Stay clearer over the wallpaper and frost automatically over overlapping windows."));
    bindFold(adaptiveFrost->fold(), s, "glass.adaptiveFrost");
    liquidCol->addWidget(adaptiveFrost);

    auto *liquidCard = new LiquidCard(client);
    QObject::connect(liquidCard, &LiquidCard::said, liquidCard, say);
    liquidCol->addWidget(liquidCard);
    appCol->addWidget(liquidGroup);

    auto *appearanceCard = section(Pages::tr("Glass appearance"), appearance,
                                   Pages::tr("Changes update Origami and your desktop live."));
    col->addWidget(appearanceCard);

    const auto refresh = [=] {
        const QString kind = s->text("glass.style");
        const bool lens = kind == "liquid";
        const auto &liq = client->liquid();
        style->setCurrent(kind);
        blur->setVisible(kind != "clear");
        presets->setVisible(lens);
        if (lens) {
            const int op = s->intValue("glass.opacity"), bl = s->intValue("glass.blur"),
                      rf = s->intValue("glass.refraction"), hi = s->intValue("glass.highlights"),
                      di = s->intValue("glass.dispersion"), dp = s->intValue("glass.depth"),
                      ti = s->intValue("glass.tint");
            if (op == 86 && bl == 14 && rf == 45 && hi == 60 && di == 15 && dp == 12 && ti == 28)
                presets->setCurrent(QStringLiteral("liquid"));
            else if (op == 80 && bl == 8 && rf == 60 && hi == 75 && di == 25 && dp == 14 && ti == 16)
                presets->setCurrent(QStringLiteral("crystal"));
            else if (op == 90 && bl == 20 && rf == 30 && hi == 45 && di == 10 && dp == 10 && ti == 48)
                presets->setCurrent(QStringLiteral("tinted"));
            else
                presets->setCurrent(QString());
        }
        liquidGroup->setVisible(lens);
        // Keep the page clean: only show the Liquid plugin status card when attention is needed.
        liquidCard->setVisible(lens && !liq.state.isEmpty() && (liq.state != "ready" || liq.rebuilding));
        hint->setText(lens ? Pages::tr("Drag the preview pane to inspect edge refraction and highlights.")
                           : kind == "clear" ? Pages::tr("Clear keeps the backdrop sharp. Raise opacity for stronger contrast.")
                                             : Pages::tr("Drag the preview pane across the backdrop to check readability."));
        preview->setGlass(s->boolValue("glass.enabled"), kind, s->intValue("glass.blur"), s->intValue("glass.opacity"),
                          s->intValue("glass.refraction"), s->intValue("glass.highlights"),
                          s->intValue("glass.dispersion"), s->intValue("glass.depth"), s->intValue("glass.tint"));
    };
    refresh();
    QObject::connect(client, &OrigamiClient::liquidChanged, body, refresh);
    QObject::connect(client, &OrigamiClient::modulesChanged, body, refresh);
    QObject::connect(s, &Settings::changed, body, [refresh](const QString &k) {
        if (k.startsWith("glass.")) refresh();
    });

    // Apps that stay solid: games and video side by side, plus custom classes.
    auto *solid = new QWidget;
    auto *solidCol = new QVBoxLayout(solid);
    solidCol->setContentsMargins(0, 0, 0, 0);
    solidCol->setSpacing(10);
    auto *solidToggles = new QHBoxLayout;
    solidToggles->setSpacing(12);
    auto *games = new FoldRow(Pages::tr("Games"), Pages::tr("Keep game windows opaque."));
    bindFold(games->fold(), s, "glass.solidGames");
    solidToggles->addWidget(games, 1);
    auto *video = new FoldRow(Pages::tr("Video"), Pages::tr("Keep video windows opaque."));
    bindFold(video->fold(), s, "glass.solidVideo");
    solidToggles->addWidget(video, 1);
    solidCol->addLayout(solidToggles);
    solidCol->addWidget(new SolidApps(s, client));
    exceptions->addWidget(section(Pages::tr("Apps that stay solid"), solid,
                           Pages::tr("Exclude these windows from transparency and Liquid effects.")));
    return body;
}

QWidget *preferencesTabBody(Settings *s) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    auto *motion = new SpecimenPicker;
    motion->setAccessibleName(Pages::tr("Motion"));
    motion->setMinimumHeight(150);
    motion->setOptions({{"full", Pages::tr("Full"), [](QPainter &p, const QRectF &r, bool c) { paintMotion(p, r, c, "full"); }},
                        {"reduced", Pages::tr("Reduced"), [](QPainter &p, const QRectF &r, bool c) { paintMotion(p, r, c, "reduced"); }},
                        {"off", Pages::tr("Off"), [](QPainter &p, const QRectF &r, bool c) { paintMotion(p, r, c, "off"); }}});
    bindPicker(motion, s, "interface.motion");
    col->addWidget(section(Pages::tr("Motion"), motion, Pages::tr("Full springs and folds; Reduced glides without overshoot; Off jumps straight there.")));

    auto *bursts = new FoldRow(Pages::tr("Paper bursts"), Pages::tr("A flutter of paper when you fold something on. Only with Full motion."));
    bindFold(bursts->fold(), s, "interface.bursts");
    col->addWidget(bursts);
    return body;
}

QWidget *profilesTabBody(OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);
    auto *profiles = new ProfileList(client);
    QObject::connect(profiles, &ProfileList::said, profiles, say);
    col->addWidget(section(Pages::tr("Profiles"), profiles,
                           Pages::tr("A whole setup under one name: Origami's settings and parts, the theme, the font and the icons.")));
    return body;
}

QWidget *lockTabBody(Settings *s, OrigamiClient *client) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    col->addWidget(moduleRow(client, "origami.lock", Pages::tr("Origami's lock screen style"),
                             Pages::tr("Styles the lock screen you have: Omarchy's, hyprlock on Hyprland, or swaylock on "
                                       "niri and Mango. Unlocking, with a password or a fingerprint, stays the locker's own. "
                                       "Turning it off puts the locker's own look back.")));

    auto *style = new SpecimenPicker;
    style->setAccessibleName(Pages::tr("Lock screen style"));
    style->setMinimumHeight(150);
    QList<SpecimenPicker::Option> options;
    for (const QString &id : {QStringLiteral("omarchy"), QStringLiteral("glass"), QStringLiteral("paper"),
                              QStringLiteral("outline"), QStringLiteral("underline")})
        options.append({id, Settings::lockStyleName(id),
                        [id](QPainter &p, const QRectF &r, bool c) { paintLockStyle(p, r, c, id); }});
    style->setOptions(options);
    bindPicker(style, s, "lock.style");
    col->addWidget(section(Pages::tr("Password field"), style,
                           Pages::tr("Every style takes its colours from your theme, so it changes with it.")));

    auto *boot = new Ink(Pages::tr("The screen that unlocks your drive at boot already wears your theme: Omarchy colours it "
                                   "each time the theme changes, including every theme Origami puts on."),
                         13, QFont::Normal, Ink::Soft);
    boot->setWordWrap(true);
    QWidget *bootSection = section(Pages::tr("At boot"), boot);
    col->addWidget(bootSection);

    // A login screen of its own (SDDM, no encrypted drive): Origami's theme for it.
    auto *loginRow = new FoldRow(Pages::tr("Origami's login screen"),
                                 Pages::tr("Your theme's colours on the login screen, with the time and one field for the "
                                           "password. Asks for admin rights; turning it off puts SDDM's own choice back."));
    loginRow->setObjectName("loginRow");
    col->addWidget(loginRow);
    const auto refreshLogin = [client, loginRow, bootSection] {
        const auto &l = client->login();
        loginRow->setVisible(l.offered);
        loginRow->fold()->blockSignals(true);
        loginRow->fold()->setChecked(l.active);
        loginRow->fold()->blockSignals(false);
        bootSection->setVisible(l.encrypted);
    };
    refreshLogin();
    QObject::connect(client, &OrigamiClient::loginChanged, loginRow, refreshLogin);
    QObject::connect(loginRow->fold(), &FoldSwitch::toggled, client, [client](bool on) { client->setLogin(on); });
    return body;
}

QWidget *shortcutsTabBody(OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);
    col->addWidget(moduleRow(client, "origami.shortcuts", Pages::tr("Remap desktop shortcuts"),
                             Pages::tr("Applies your remapped Omarchy and desktop shortcuts when Hyprland loads. "
                                       "Turning it off restores every key and removes Origami's hook from hyprland.lua.")));
    auto *view = new ShortcutsView(client);
    QObject::connect(view, &ShortcutsView::said, view, [say](const QString &m, bool p) { say(m, p); });
    col->addWidget(view);
    return body;
}
} // namespace

void Pages::onTabChanged(QWidget *pageWidget, const std::function<void()> &callback) {
    if (auto *deck = dynamic_cast<TabDeck *>(pageWidget->findChild<QWidget *>("tabDeck")))
        deck->changed = callback;
}

bool Pages::selectTab(QWidget *pageWidget, const QString &tabId) {
    if (!pageWidget)
        return false;
    if (auto *deck = dynamic_cast<TabDeck *>(pageWidget->findChild<QWidget *>(QStringLiteral("tabDeck"))))
        return deck->select(tabId);
    return false;
}

QString Pages::currentTab(QWidget *pageWidget) {
    if (!pageWidget)
        return {};
    if (auto *deck = dynamic_cast<TabDeck *>(pageWidget->findChild<QWidget *>(QStringLiteral("tabDeck"))))
        return deck->current();
    return {};
}

QWidget *Pages::activeTabWidget(QWidget *pageWidget) {
    if (!pageWidget)
        return nullptr;
    if (auto *deck = dynamic_cast<TabDeck *>(pageWidget->findChild<QWidget *>(QStringLiteral("tabDeck"))))
        return deck->activeWidget();
    return pageWidget;
}

QWidget *Pages::appearance(Settings *s, OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    auto *studio = new ThemeStudio(client);
    QObject::connect(studio, &ThemeStudio::said, studio, say);

    auto *manager = new ThemeManager(client, s);
    QObject::connect(manager, &ThemeManager::said, manager, say);
    QWidget *pg = tabbedPage(tr("Themes"),
                             tr("Choose, create, or schedule desktop themes."),
                             {{"themes", tr("Installed"), manager},
                              {"browse", tr("Discover"), browseThemes(s, say, client)},
                              {"studio", tr("Create"), studio},
                              {"schedule", tr("Schedule"), themeOptions(s, client)}});
    QObject::connect(manager, &ThemeManager::edit, pg, [pg, studio](const QString &id) {
        Pages::selectTab(pg, QStringLiteral("studio"));
        studio->loadTheme(id);
    });
    return pg;
}

QWidget *Pages::colours(Settings *s, OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    return page(tr("Colours & Fonts"), tr("App colours, fonts and icons."), coloursTabBody(s, client, say));
}

QWidget *Pages::profiles(OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    return page(tr("Profiles"), tr("Save and restore desktop setups."), profilesTabBody(client, say));
}

QWidget *Pages::displays(OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    auto *manager = new DisplayManager(client);
    QObject::connect(manager, &DisplayManager::said, manager, say);
    manager->setOpen(true);
    return page(tr("Displays"), tr("Arrange monitors and adjust resolution, scale and refresh rate."), manager);
}

QWidget *Pages::general(Settings *s, const std::function<void()> &disable) {
    auto *advanced = new QWidget;
    auto *layout = new QVBoxLayout(advanced);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *kill = new PaperButton(tr("Kill Origami"));
    QObject::connect(kill, &PaperButton::clicked, kill, disable);
    layout->addWidget(section(tr("Disable or remove Origami"), kill,
        tr("Disable Origami first. To uninstall, reopen it and choose Advanced → Remove Origami.")));
    return tabbedPage(tr("Preferences"), tr("Customise Origami and control the background service."),
                      {{"preferences", tr("General"), preferencesTabBody(s)},
                       {"advanced", tr("Advanced"), advanced}});
}

QWidget *Pages::themes(Settings *s, OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    auto *body = themesTabBody(client);
    auto *col = qobject_cast<QVBoxLayout *>(body->layout());
    auto *around = new AroundTheme(client);
    QObject::connect(around, &AroundTheme::said, around, say);
    col->addWidget(section(tr("Around the theme"), around, tr("Omarchy's monospace font and app icons, kept when the theme changes.")));
    col->addWidget(appColours(s, client));
    return page(tr("Themes"), tr("Put on any theme, and Ctrl + Z puts the last one back."), body);
}

QWidget *Pages::appColours(Settings *s, OrigamiClient *client) {
    auto *box = new QWidget;
    auto *col = new QVBoxLayout(box);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(12);
    auto *use = new FoldRow(tr("Origami's app colours"),
                            tr("Turn off to use system colours for GTK, Qt and Chromium browsers."));
    use->setObjectName("appColoursToggle");
    col->addWidget(use);
    QObject::connect(use->fold(), &FoldSwitch::toggled, box, [s, client](bool on) {
        const QString current = s->text("apps.scheme");
        if (on && current != "light" && current != "dark" && current != "matugen")
            s->set("apps.scheme", "matugen");
        if (client->module("origami.apps").enabled != on)
            client->setModule("origami.apps", on);
    });
    auto *scheme = new SpecimenPicker;
    scheme->setObjectName("appScheme");
    scheme->setAccessibleName(tr("App colours"));
    scheme->setMinimumHeight(150);
    const auto themeOwn = [client](const char *key, const QColor &fallback) {
        for (const auto &t : client->themes().list)
            if (t.current)
                return t.color(key, fallback);
        return fallback;
    };
    QList<SpecimenPicker::Option> options;
    options.append({"matugen", Settings::appSchemeName("matugen"), [themeOwn](QPainter &p, const QRectF &r, bool c) {
                        const Style &st = Style::get();
                        const QColor accent = themeOwn("accent", st.accent());
                        const QColor bg = themeOwn("background", st.paper());
                        const QColor fg = themeOwn("foreground", st.ink());
                        // Material You tonal elevation preview: surface tinted subtly by the seed.
                        const QColor surface = Style::mix(bg, accent, 0.10);
                        const QColor container = Style::mix(bg, accent, 0.20);
                        paintAppScheme(p, r, c, container, surface, fg, accent);
                    }});
    options.append({"light", Settings::appSchemeName("light"), [](QPainter &p, const QRectF &r, bool c) {
                        paintAppScheme(p, r, c, QColor("#f6f6f7"), Qt::white, QColor("#1e1e22"), Style::get().accent());
                    }});
    options.append({"dark", Settings::appSchemeName("dark"), [](QPainter &p, const QRectF &r, bool c) {
                        paintAppScheme(p, r, c, QColor("#1b1b1f"), QColor("#242429"), QColor("#e8e8eb"), Style::get().accent());
                    }});
    scheme->setOptions(options);
    bindPicker(scheme, s, "apps.scheme");
    col->addWidget(scheme);

    // Matugen Material You options (shown when apps.scheme == "matugen").
    auto *matugenBox = new QWidget;
    matugenBox->setObjectName("appMatugen");
    auto *matugenCol = new QVBoxLayout(matugenBox);
    matugenCol->setContentsMargins(0, 4, 0, 0);
    matugenCol->setSpacing(10);

    auto *srcRow = new QHBoxLayout;
    srcRow->setSpacing(12);
    auto *srcWords = new QVBoxLayout;
    srcWords->setSpacing(2);
    srcWords->addWidget(new Ink(tr("Matugen seed source"), 13, QFont::DemiBold));
    srcWords->addWidget(new Ink(tr("Sample the active wallpaper (falls back to theme accent for videos) or seed from the theme's accent."),
                                12, QFont::Normal, Ink::Soft));
    srcRow->addLayout(srcWords, 1);
    auto *srcChips = new ChipRow(matugenBox);
    srcChips->setObjectName("appMatugenSource");
    srcChips->setAccessibleName(tr("Matugen seed source"));
    srcChips->setChips({{"wallpaper", tr("Wallpaper")}, {"theme", tr("Theme accent")}});
    srcChips->setCurrent(s->text("apps.matugenSource"));
    QObject::connect(srcChips, &ChipRow::picked, s, [s](const QString &v) { s->set("apps.matugenSource", v); });
    QObject::connect(s, &Settings::changed, srcChips, [srcChips, s](const QString &k) {
        if (k == "apps.matugenSource")
            srcChips->setCurrent(s->text(k));
    });
    srcRow->addWidget(srcChips);
    matugenCol->addLayout(srcRow);

    auto *typeRow = new QVBoxLayout;
    typeRow->setSpacing(6);
    typeRow->addWidget(new Ink(tr("Matugen palette style"), 13, QFont::DemiBold));
    auto *typeChips = new ChipRow(matugenBox);
    typeChips->setObjectName("appMatugenType");
    typeChips->setAccessibleName(tr("Matugen palette style"));
    typeChips->setChips({
        {"tonal-spot", tr("Tonal Spot")},
        {"vibrant", tr("Vibrant")},
        {"expressive", tr("Expressive")},
        {"fidelity", tr("Fidelity")},
        {"content", tr("Content")},
        {"neutral", tr("Neutral")},
        {"monochrome", tr("Mono")},
    });
    typeChips->setCurrent(s->text("apps.matugenType"));
    QObject::connect(typeChips, &ChipRow::picked, s, [s](const QString &v) { s->set("apps.matugenType", v); });
    QObject::connect(s, &Settings::changed, typeChips, [typeChips, s](const QString &k) {
        if (k == "apps.matugenType")
            typeChips->setCurrent(s->text(k));
    });
    typeRow->addWidget(typeChips);
    matugenCol->addLayout(typeRow);
    col->addWidget(matugenBox);

    auto *browserRow = new FoldRow(tr("Theme Chromium browsers"),
                                   tr("Apply the palette's Material You seed colour to Chrome, Chromium, Brave, Edge, Vivaldi and Helium immediately."));
    browserRow->setObjectName("appBrowserRow");
    bindFold(browserRow->fold(), s, "apps.browser");
    col->addWidget(browserRow);

    const auto syncPanels = [s, client, use, matugenBox, browserRow, scheme] {
        const auto module = client->module("origami.apps");
        const QString sc = s->text("apps.scheme");
        const bool active = module.enabled && sc != "system";
        use->fold()->setChecked(active);
        use->setEnabled(client->status() == OrigamiClient::Status::Ready && client->busyModule().isEmpty() && module.fits);
        scheme->setVisible(active);
        matugenBox->setVisible(active && sc == "matugen");
        browserRow->setVisible(active);
    };
    QObject::connect(client, &OrigamiClient::modulesChanged, box, syncPanels);
    QObject::connect(client, &OrigamiClient::statusChanged, box, syncPanels);
    syncPanels();
    QObject::connect(s, &Settings::changed, box, [syncPanels](const QString &k) {
        if (k.startsWith("apps."))
            syncPanels();
    });
    return section(tr("App colours"), box,
                   tr("Matugen builds a palette from your wallpaper or theme accent. Light and Dark keep the theme's accent."));
}

static QVBoxLayout *tabColumn() {
    auto *column = new QVBoxLayout(new QWidget);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(14);
    return column;
}

QWidget *Pages::bar(Settings *s, OrigamiClient *client) {
    auto *widgets = tabColumn();
    auto *behaviour = tabColumn();
    return tabbedPage(tr("Bar & Island"), tr("Shape it, then put it where you want it."),
                      {{"bar", tr("Style"), barTabBody(s, client, widgets, behaviour)},
                       {"widgets", tr("Widgets"), widgets->parentWidget()},
                       {"behaviour", tr("Behaviour"), behaviour->parentWidget()}});
}

QWidget *Pages::spotlight(Settings *s, OrigamiClient *client, const std::function<void()> &tryIt) {
    return page(tr("Spotlight"), tr("One search for your whole desktop."), spotlightTabBody(s, client, tryIt));
}

QWidget *Pages::wallpapers(Settings *s, OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    auto *library = new WallpaperLibrary(client);
    QObject::connect(library, &WallpaperLibrary::said, library, say);

    auto *discover = new UnifiedDiscoverView(client);
    QObject::connect(discover, &UnifiedDiscoverView::said, discover, say);

    auto *sources = new WallpaperSourcesView(client);
    QObject::connect(sources, &WallpaperSourcesView::said, sources, say);

    auto *colors = new WallpaperColors(client);
    QObject::connect(colors, &WallpaperColors::said, colors, say);

    auto *motionPage = new QWidget;
    auto *motionPageCol = new QVBoxLayout(motionPage);
    motionPageCol->setContentsMargins(0, 0, 0, 0);
    motionPageCol->setSpacing(14);

    // Native Steam Wallpaper Engine (default animated wallpaper engine)
    auto *weCard = new Card;
    auto *weCol = new QVBoxLayout(weCard);
    weCol->setContentsMargins(20, 16, 20, 16);
    weCol->setSpacing(10);
    auto *weTitle = new Ink(tr("Steam Wallpaper Engine (Default)"), 15, QFont::DemiBold, Ink::Strong, weCard);
    auto *weSummary = new Ink(tr("Checking Steam account and Wallpaper Engine library…"), 13, QFont::Normal, Ink::Soft, weCard);
    weSummary->setWordWrap(true);
    auto *weMeta = new Ink({}, 12, QFont::Normal, Ink::Faint, weCard);
    weMeta->setWordWrap(true);
    auto *weBtns = new QHBoxLayout;
    weBtns->setSpacing(8);
    auto *weInstallBtn = new PaperButton(tr("Install in Steam"), false, weCard);
    auto *weWorkshopBtn = new PaperButton(tr("Browse Steam Workshop"), false, weCard);
    auto *weRefreshBtn = new PaperButton(tr("Refresh"), false, weCard);
    weBtns->addWidget(weInstallBtn);
    weBtns->addWidget(weWorkshopBtn);
    weBtns->addWidget(weRefreshBtn);
    weBtns->addStretch(1);
    weCol->addWidget(weTitle);
    weCol->addWidget(weSummary);
    weCol->addWidget(weMeta);
    weCol->addLayout(weBtns);

    const auto syncWeCard = [client, weSummary, weMeta, weInstallBtn] {
        const auto &st = client->wallpaperEngineStatus();
        weSummary->setText(st.summary.isEmpty()
                               ? tr("Sign into Steam in the desktop app with Wallpaper Engine in your library to browse and play Workshop wallpapers natively.")
                               : st.summary);
        QStringList bits;
        if (st.steamSignedIn)
            bits << tr("Steam account: %1").arg(st.personaName);
        if (st.owned)
            bits << (st.installed ? tr("Wallpaper Engine installed") : tr("Wallpaper Engine owned (not yet downloaded)"));
        if (!st.runner.isEmpty())
            bits << tr("Renderer: %1").arg(st.runner);
        weMeta->setText(bits.join(QStringLiteral(" · ")));
        weInstallBtn->setVisible(st.owned && !st.installed);
    };
    syncWeCard();
    QObject::connect(client, &OrigamiClient::wallpaperEngineStatusChanged, weCard, syncWeCard);
    QObject::connect(weInstallBtn, &PaperButton::clicked, weCard, [] {
        QDesktopServices::openUrl(QUrl(QStringLiteral("steam://install/431960")));
    });
    QObject::connect(weWorkshopBtn, &PaperButton::clicked, weCard, [] {
        QDesktopServices::openUrl(QUrl(QStringLiteral("steam://url/SteamWorkshopPage/431960")));
    });
    QObject::connect(weRefreshBtn, &PaperButton::clicked, weCard, [client] {
        client->refreshWallpaperEngineStatus();
        client->refreshSources();
    });
    motionPageCol->addWidget(section(tr("Wallpaper Engine"), weCard,
                                     tr("Wallpaper Engine is the default animated engine. Video Workshop items play natively via owe; Scene/Web items use linux-wallpaperengine when installed.")));

    motionPageCol->addWidget(section(tr("Slideshow"), new Slideshow(s), tr("Choose a source and interval. Library slideshows skip videos and pause when no pictures match.")));

    // Moving wallpapers: Omarchy plays them; Origami says when to rest.
    auto *motion = new QWidget;
    auto *motionCol = new QVBoxLayout(motion);
    motionCol->setContentsMargins(0, 0, 0, 0);
    motionCol->setSpacing(10);
    motionCol->addWidget(moduleRow(client, "origami.motion", tr("Play moving wallpapers lightly"),
                                   tr("A fullscreen app always pauses a moving wallpaper. These say when else it rests.")));
    auto *covered = new FoldRow(tr("Pause under windows"), tr("Plays only while the desktop shows; a still frame stays behind your windows."));
    bindFold(covered->fold(), s, "motion.pauseCovered");
    motionCol->addWidget(covered);
    auto *battery = new SpecimenPicker;
    battery->setAccessibleName(tr("Moving wallpapers on battery"));
    battery->setMinimumHeight(120);
    battery->setOptions({{"play", tr("Keep playing"), [](QPainter &p, const QRectF &r, bool c) { paintBattery(p, r, c, "play"); }},
                         {"pause", tr("Hold the frame"), [](QPainter &p, const QRectF &r, bool c) { paintBattery(p, r, c, "pause"); }},
                         {"poster", tr("A still picture"), [](QPainter &p, const QRectF &r, bool c) { paintBattery(p, r, c, "poster"); }}});
    bindPicker(battery, s, "motion.battery");
    motionCol->addWidget(battery);
    motionPageCol->addWidget(section(tr("Moving wallpapers"), motion, tr("On battery, a still picture lasts longest. Enable MotionBGs or Pexels Videos under Aggregators to discover more.")));

    auto *palette = new QWidget;
    auto *paletteCol = new QVBoxLayout(palette);
    paletteCol->setContentsMargins(0, 0, 0, 0);
    paletteCol->addWidget(colors);

    QWidget *pg = tabbedPage(tr("Wallpapers"),
                             tr("Choose a background, discover pictures or set up a slideshow."),
                             {{"library", tr("Library"), library},
                              {"pictures", tr("Discover"), discover},
                              {"motion", tr("Motion"), motionPage},
                              {"palette", tr("Palette"), palette},
                              {"sources", tr("Sources"), sources}});
    QObject::connect(discover, &UnifiedDiscoverView::openAggregators, pg, [pg] {
        Pages::selectTab(pg, QStringLiteral("sources"));
    });
    return pg;
}

QWidget *Pages::shells(OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    auto *list = new ShellList(client);
    QObject::connect(list, &ShellList::said, list, say);
    return page(tr("Shells"), tr("Paste a GitHub link or install commands. For a custom launcher, use owner/repo#path/to/launcher."), list,
                tr("Origami builds the reviewed commit in a private folder. Pasted commands are never run. Only install code you trust."));
}

QWidget *Pages::frames(Settings *s, OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    auto *snapping = tabColumn();
    return tabbedPage(tr("Windows"), tr("Gaps, corners and borders, shaped by hand."),
                      {{"frames", tr("Layout"), framesTabBody(s, client, say, snapping)},
                       {"snapping", tr("Snapping"), snapping->parentWidget()}});
}

QWidget *Pages::glass(Settings *s, OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    auto *exceptions = tabColumn();
    return tabbedPage(tr("Glass"), tr("How much of the wallpaper shows through, and how it bends."),
                      {{"glass", tr("Appearance"), glassTabBody(s, client, say, exceptions)},
                       {"exceptions", tr("App Exceptions"), exceptions->parentWidget()}});
}

QWidget *Pages::lock(Settings *s, OrigamiClient *client) {
    return page(tr("Lock & Login"), tr("How the lock and login screens look while they wait for you."), lockTabBody(s, client),
                tr("Saved as you go, and on your lock screen while the style is on."));
}

QWidget *Pages::interface(Settings *s, OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    auto *body = preferencesTabBody(s);
    auto *col = qobject_cast<QVBoxLayout *>(body->layout());
    auto *profiles = new ProfileList(client);
    QObject::connect(profiles, &ProfileList::said, profiles, say);
    col->addWidget(section(tr("Profiles"), profiles,
                           tr("A whole setup under one name: Origami's settings and parts, the theme, the font and the icons.")));

    return page(tr("Interface"), tr("How Origami itself moves and feels, and whole setups to keep."), body);
}

namespace {
// A paper crane, folded flat: the picture on pages still to come.
class Crane : public QWidget {
public:
    Crane() { setMinimumSize(220, 160); }

protected:
    void paintEvent(QPaintEvent *) override {
        const Style &st = Style::get();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal s = qMin(width() / 1.5, qreal(height()));
        const QPointF o(width() / 2.0 - s * 0.75, (height() - s) / 2.0);
        const auto P = [&](qreal x, qreal y) { return o + QPointF(x * s, y * s); };
        const QList<QPair<QPolygonF, int>> faces = {
            {QPolygonF({P(0.55, 0.62), P(0.75, 0.05), P(0.8, 0.62)}), 4},
            {QPolygonF({P(0.8, 0.62), P(0.75, 0.05), P(1.0, 0.55)}), 5},
            {QPolygonF({P(0.55, 0.62), P(0.8, 0.62), P(0.72, 0.85)}), 3},
            {QPolygonF({P(0.8, 0.62), P(1.0, 0.55), P(0.72, 0.85)}), 2},
            {QPolygonF({P(0.55, 0.62), P(0.2, 0.25), P(0.12, 0.2), P(0.6, 0.72)}), 1},
            {QPolygonF({P(1.0, 0.55), P(1.28, 0.3), P(1.36, 0.36), P(0.9, 0.7)}), 0},
        };
        for (const auto &f : faces) {
            p.setPen(QPen(st.line(), 1));
            p.setBrush(Style::mix(st.paperHi(), st.spectrum(f.second), 0.35));
            p.drawPolygon(f.first);
        }
    }
};
} // namespace

QWidget *Pages::shortcuts(Settings *s, OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    Q_UNUSED(s);
    return page(tr("Shortcuts"),
                tr("Pick any shortcut and press its new keys. Conflicts offer a swap or replace."),
                shortcutsTabBody(client, say),
                tr("Origami's shortcuts update live; desktop remaps reload Hyprland and come off cleanly on removal."));
}

QWidget *Pages::apps(OrigamiClient *client, const std::function<void(const QString &, bool)> &say) {
    auto *view = new AppsPage(client);
    QObject::connect(view, &AppsPage::said, view, [say](const QString &m, bool p) { say(m, p); });
    return page(tr("Apps"),
                tr("Inspect and bulk remove installed apps, Flatpaks and webapps."),
                view,
                tr("Removals run through origamid; system packages ask for admin permission when needed."));
}


QWidget *Pages::soon(const QString &id, const QString &title, const QString &promise) {
    auto *body = new Card;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(30, 30, 30, 34);
    col->setSpacing(10);
    col->addWidget(new Crane, 0, Qt::AlignHCenter);
    auto *line = new Ink(tr("Still being folded"), 18, QFont::DemiBold);
    line->setAlignment(Qt::AlignHCenter);
    col->addWidget(line);
    auto *words = new Ink(promise, 14, QFont::Normal, Ink::Soft);
    words->setAlignment(Qt::AlignHCenter);
    col->addWidget(words);
    Q_UNUSED(id);
    return page(title, tr("Arrives in a coming wave."), body);
}
