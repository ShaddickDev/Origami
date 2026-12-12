#include "pages.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QScrollArea>
#include <QScrollBar>
#include <QtMath>
#include <QVBoxLayout>

#include "barplacer.h"
#include "chrome.h"
#include "desktopmap.h"
#include "dial.h"
#include "foldswitch.h"
#include "home.h"
#include "prismmark.h"
#include "rail.h"
#include "prefixkeys.h"
#include "settings.h"
#include "specimen.h"
#include "stage.h"
#include "style.h"

namespace {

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
    fold->setChecked(s->boolValue(key));
    QObject::connect(fold, &FoldSwitch::toggled, s, [s, key](bool on) { s->set(key, on); });
    QObject::connect(s, &Settings::changed, fold, [fold, s, key](const QString &k) {
        if (k == key)
            fold->setChecked(s->boolValue(key));
    });
}

void bindDial(Dial *dial, Settings *s, const QString &key, const QString &unit) {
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

// A tiny screen for the specimen cards.
QRectF screenIn(QPainter &p, const QRectF &area) {
    const Style &st = Style::get();
    QRectF s = area;
    const qreal h = qMin(area.height(), area.width() * 0.6);
    s.setHeight(h);
    s.moveCenter(area.center());
    QLinearGradient wall(s.topLeft(), s.bottomRight());
    wall.setColorAt(0, Style::mix(st.ground(), st.spectrum(4), 0.3));
    wall.setColorAt(1, Style::mix(st.ground(), st.spectrum(5), 0.3));
    p.setPen(Qt::NoPen);
    p.setBrush(wall);
    p.drawRoundedRect(s, 3, 3);
    return s;
}

void paintBarStyle(QPainter &p, const QRectF &area, bool chosen, const QString &style) {
    const Style &st = Style::get();
    const QRectF s = screenIn(p, area);
    const qreal thick = s.height() * 0.12;
    QRectF bar;
    if (style == "island")
        bar = QRectF(s.center().x() - s.width() * 0.2, s.top() + thick * 0.5, s.width() * 0.4, thick);
    else if (style == "floating")
        bar = QRectF(s.left() + thick * 0.5, s.top() + thick * 0.5, s.width() - thick, thick);
    else
        bar = QRectF(s.left(), s.top(), s.width(), thick);
    p.setBrush(chosen ? st.accent() : st.paperHi());
    const qreal r = style == "island" ? thick / 2 : style == "floating" ? 3 : 0;
    p.drawRoundedRect(bar, r, r);
    p.setBrush(Style::alpha(st.ground(), 0.85));
    const qreal top = bar.bottom() + thick * 0.5;
    p.drawRoundedRect(QRectF(s.left() + 6, top, s.width() * 0.55 - 9, s.bottom() - top - 6), 2, 2);
    p.drawRoundedRect(QRectF(s.left() + s.width() * 0.55 + 3, top, s.width() * 0.45 - 9, s.bottom() - top - 6), 2, 2);
}

// Where Spotlight opens: hanging from an island bar, or in the middle.
void paintSpotlightPlace(QPainter &p, const QRectF &area, bool chosen, const QString &place) {
    const Style &st = Style::get();
    const QRectF s = screenIn(p, area);
    const qreal thick = s.height() * 0.1;
    const QRectF island(s.center().x() - s.width() * 0.18, s.top() + thick * 0.4, s.width() * 0.36, thick);
    p.setBrush(st.paperHi());
    p.drawRoundedRect(island, thick / 2, thick / 2);
    QRectF panel(0, 0, s.width() * 0.5, s.height() * 0.42);
    if (place == "auto") {
        // Grown out of the island, sharing its middle.
        panel.moveTopLeft(QPointF(s.center().x() - panel.width() / 2, island.bottom() + 2));
        p.setBrush(chosen ? st.accent() : Style::mix(st.paperHi(), st.ink(), 0.12));
        QPainterPath neck;
        neck.addRoundedRect(QRectF(island.left() + island.width() * 0.2, island.center().y(), island.width() * 0.6, panel.top() - island.center().y() + 3), 2, 2);
        p.drawPath(neck);
    } else {
        panel.moveCenter(s.center() + QPointF(0, thick * 0.3));
        p.setBrush(Style::alpha(QColor(0, 0, 0), 0.18));
        p.drawRoundedRect(s.adjusted(0, island.bottom() - s.top() + 2, 0, 0), 3, 3);
    }
    p.setBrush(chosen ? st.accent() : Style::mix(st.paperHi(), st.ink(), 0.12));
    p.drawRoundedRect(panel, 4, 4);
    // A field and three results.
    p.setBrush(chosen ? Style::alpha(st.onAccent(), 0.9) : st.paperHi());
    p.drawRoundedRect(QRectF(panel.left() + 6, panel.top() + 6, panel.width() - 12, panel.height() * 0.2), 2, 2);
    p.setBrush(chosen ? Style::alpha(st.onAccent(), 0.45) : Style::alpha(st.ink(), 0.25));
    for (int i = 0; i < 3; ++i)
        p.drawRoundedRect(QRectF(panel.left() + 8, panel.top() + panel.height() * (0.38 + i * 0.19), panel.width() * (0.6 - i * 0.12), panel.height() * 0.09), 1, 1);
}

void paintGlassStyle(QPainter &p, const QRectF &area, bool chosen, const QString &style) {
    const Style &st = Style::get();
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 3; ++i) {
        QRadialGradient g(area.topLeft() + QPointF(area.width() * (0.2 + 0.3 * i), area.height() * (0.35 + 0.2 * (i % 2))),
                          area.height() * 0.5);
        g.setColorAt(0, st.spectrum(i * 2));
        g.setColorAt(1, Style::alpha(st.spectrum(i * 2), 0));
        p.setBrush(g);
        p.drawRect(area);
    }
    const QRectF pane = area.adjusted(area.width() * 0.2, area.height() * 0.18, -area.width() * 0.2, -area.height() * 0.18);
    const qreal r = 6;
    if (style == "frosted") {
        p.setBrush(Style::alpha(st.paperHi(), 0.72));
        p.drawRoundedRect(pane, r, r);
    } else if (style == "liquid") {
        p.setBrush(Style::alpha(st.paperHi(), 0.35));
        p.drawRoundedRect(pane, r, r);
        QLinearGradient rim(pane.topLeft(), pane.bottomRight());
        rim.setColorAt(0, QColor(255, 255, 255, 230));
        rim.setColorAt(0.5, QColor(255, 255, 255, 30));
        rim.setColorAt(1, QColor(255, 255, 255, 160));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QBrush(rim), 2));
        p.drawRoundedRect(pane, r, r);
    } else {
        p.setBrush(Style::alpha(st.paperHi(), 0.12));
        p.setPen(QPen(QColor(255, 255, 255, 90), 1));
        p.drawRoundedRect(pane, r, r);
    }
    if (chosen) {
        p.setPen(QPen(st.accent(), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(pane.adjusted(-3, -3, 3, 3), r + 3, r + 3);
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

QWidget *Pages::home(OrigamiClient *client) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    // Up time beside the theme being worn, then every theme on a shelf.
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
    nowCol->addWidget(new ThemeNow(client));
    top->addWidget(nowCard, 3);
    col->addLayout(top);

    auto *shelf = new ThemeShelf(client);
    col->addWidget(section(tr("Themes"), shelf,
                           tr("Click a theme to put it on. Omarchy applies it, just as from its own switcher.")));

    auto *mapCard = new Card;
    auto *mapCol = new QVBoxLayout(mapCard);
    mapCol->setContentsMargins(18, 16, 18, 18);
    auto *map = new DesktopMap(client);
    map->setMinimumHeight(330);
    mapCol->addWidget(map, 1);
    auto *start = new PaperButton(tr("Start origamid"), true);
    auto *startRow = new QHBoxLayout;
    startRow->addStretch(1);
    startRow->addWidget(start);
    startRow->addStretch(1);
    mapCol->addLayout(startRow);
    const auto showStart = [client, start] { start->setVisible(client->status() == OrigamiClient::Status::Missing); };
    showStart();
    QObject::connect(client, &OrigamiClient::statusChanged, start, showStart);
    QObject::connect(start, &PaperButton::clicked, client, [client] { client->start(); });
    col->addWidget(mapCard);
    col->addWidget(new Ink(tr("Click a window to focus it, or a workspace to go there. Drag a window onto a workspace to send it there."),
                           13, QFont::Normal, Ink::Faint));

    return page(tr("Your desktop"), tr("Everything Origami can see, live. Fold it into the shape you want."), body);
}

QWidget *Pages::bar(Settings *s, OrigamiClient *client) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    // The bar module itself: on puts Origami's bar on the desktop.
    auto *use = new FoldRow(tr("Origami's bar"), tr("Put Origami's bar on your desktop. Turning it off removes it and puts back everything it changed."));
    const auto showModule = [use, client] {
        const auto m = client->module("origami.bar");
        use->fold()->setChecked(m.enabled);
        use->setEnabled(client->status() == OrigamiClient::Status::Ready && client->busyModule().isEmpty() && m.fits);
    };
    showModule();
    QObject::connect(client, &OrigamiClient::modulesChanged, use, showModule);
    QObject::connect(client, &OrigamiClient::statusChanged, use, showModule);
    QObject::connect(use->fold(), &FoldSwitch::toggled, client, [client](bool on) { client->setModule("origami.bar", on); });
    col->addWidget(use);

    auto *style = new SpecimenPicker;
    style->setAccessibleName(tr("Bar style"));
    style->setMinimumHeight(170);
    style->setOptions({{"strip", tr("Strip"), [](QPainter &p, const QRectF &r, bool c) { paintBarStyle(p, r, c, "strip"); }},
                       {"island", tr("Island"), [](QPainter &p, const QRectF &r, bool c) { paintBarStyle(p, r, c, "island"); }},
                       {"floating", tr("Floating"), [](QPainter &p, const QRectF &r, bool c) { paintBarStyle(p, r, c, "floating"); }}});
    bindPicker(style, s, "bar.style");
    col->addWidget(section(tr("Style"), style, tr("Pick the bar's shape.")));

    auto *placer = new BarPlacer;
    placer->setAccessibleName(tr("Bar position"));
    placer->setMinimumHeight(240);
    placer->setEdge(s->text("bar.position"));
    placer->setBarStyle(s->text("bar.style"));
    QObject::connect(placer, &BarPlacer::placed, s, [s](const QString &edge) { s->set("bar.position", edge); });
    QObject::connect(s, &Settings::changed, placer, [placer, s](const QString &k) {
        if (k == "bar.position")
            placer->setEdge(s->text(k));
        if (k == "bar.style")
            placer->setBarStyle(s->text(k));
    });
    col->addWidget(section(tr("Position"), placer, tr("Grab the bar and drop it on any edge.")));

    auto *hide = new FoldRow(tr("Hide Omarchy's bar"), tr("While Origami's bar is showing. Omarchy's comes back when Origami's goes."));
    bindFold(hide->fold(), s, "bar.hideOmarchyBar");
    col->addWidget(hide);
    auto *autohide = new FoldRow(tr("Tuck the bar away"), tr("It slides out of sight until the pointer reaches its edge."));
    bindFold(autohide->fold(), s, "bar.autohide");
    col->addWidget(autohide);

    return page(tr("Bar"), tr("Shape it, then put it where you want it."), body,
                tr("Changes reach Origami's bar as you make them."));
}

QWidget *Pages::spotlight(Settings *s, OrigamiClient *client, const std::function<void()> &tryIt) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    // The module: Spotlight waiting in the background, on its key.
    auto *use = new FoldRow(tr("Spotlight on Super + Period"),
                            tr("Search from anywhere. The key is added while Spotlight runs and never written into Hyprland's "
                               "files; if Omarchy ever takes Super + Period, Spotlight leaves it alone."));
    const auto showModule = [use, client] {
        const auto m = client->module("origami.spotlight");
        use->fold()->setChecked(m.enabled);
        use->setEnabled(client->status() == OrigamiClient::Status::Ready && client->busyModule().isEmpty() && m.fits);
    };
    showModule();
    QObject::connect(client, &OrigamiClient::modulesChanged, use, showModule);
    QObject::connect(client, &OrigamiClient::statusChanged, use, showModule);
    QObject::connect(use->fold(), &FoldSwitch::toggled, client, [client](bool on) { client->setModule("origami.spotlight", on); });
    col->addWidget(use);

    auto *tryRow = new QWidget;
    auto *tr_ = new QHBoxLayout(tryRow);
    tr_->setContentsMargins(0, 0, 0, 0);
    auto *tryButton = new PaperButton(tr("Try it here"), true);
    QObject::connect(tryButton, &PaperButton::clicked, tryRow, tryIt);
    tr_->addWidget(tryButton);
    tr_->addSpacing(12);
    tr_->addWidget(new Ink(tr("or press Ctrl + K anywhere in Origami. Type to find apps, open windows, themes and Origami's "
                              "pages; a sum is answered as you type it."),
                           13, QFont::Normal, Ink::Soft),
                   1);
    col->addWidget(section(tr("Search"), tryRow));

    auto *keys = new PrefixKeys(s, {{"spotlight.prefix.commands", tr("Omarchy")},
                                    {"spotlight.prefix.files", tr("Files")},
                                    {"spotlight.prefix.calc", tr("Sums")},
                                    {"spotlight.prefix.themes", tr("Themes")},
                                    {"spotlight.prefix.windows", tr("Windows")}});
    keys->setAccessibleName(tr("Spotlight prefixes"));
    col->addWidget(section(tr("Prefixes"), keys,
                           tr("Start a search with one of these to look for just that. Click a key, then type the symbol "
                              "you want on it. Tab in Spotlight steps through them.")));

    auto *place = new SpecimenPicker;
    place->setAccessibleName(tr("Where Spotlight opens"));
    place->setMinimumHeight(170);
    place->setOptions({{"auto", tr("From the island"), [](QPainter &p, const QRectF &r, bool c) { paintSpotlightPlace(p, r, c, "auto"); }},
                       {"centre", tr("In the middle"), [](QPainter &p, const QRectF &r, bool c) { paintSpotlightPlace(p, r, c, "centre"); }}});
    bindPicker(place, s, "spotlight.place");
    col->addWidget(section(tr("Where it opens"), place,
                           tr("With Origami's bar as an island at the top, Spotlight can drop out of it. Otherwise it opens in the middle.")));

    return page(tr("Spotlight"), tr("One search for your whole desktop."), body);
}

QWidget *Pages::windows(Settings *s) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    auto *stageCard = new QWidget;
    auto *row = new QHBoxLayout(stageCard);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(18);
    auto *stage = new Stage;
    stage->setMinimumHeight(300);
    row->addWidget(stage, 3);
    auto *dials = new QGridLayout;
    dials->setSpacing(10);
    struct D {
        const char *key;
        QString title;
    };
    const QList<D> list = {{"windows.gapsIn", tr("Between")}, {"windows.gapsOut", tr("Edges")},
                           {"windows.rounding", tr("Corners")}, {"windows.border", tr("Border")}};
    for (int i = 0; i < list.size(); ++i) {
        auto *d = new DialCard(list[i].title);
        bindDial(d->dial(), s, list[i].key, tr("px"));
        dials->addWidget(d, i / 2, i % 2);
    }
    row->addLayout(dials, 2);

    // The stage and the dials are two views of the same settings.
    stage->setGapsIn(s->intValue("windows.gapsIn"));
    stage->setGapsOut(s->intValue("windows.gapsOut"));
    stage->setRounding(s->intValue("windows.rounding"));
    stage->setBorder(s->intValue("windows.border"));
    QObject::connect(stage, &Stage::gapsInChanged, s, [s](int v) { s->set("windows.gapsIn", v); });
    QObject::connect(stage, &Stage::gapsOutChanged, s, [s](int v) { s->set("windows.gapsOut", v); });
    QObject::connect(stage, &Stage::roundingChanged, s, [s](int v) { s->set("windows.rounding", v); });
    QObject::connect(s, &Settings::changed, stage, [stage, s](const QString &k) {
        if (k == "windows.gapsIn")
            stage->setGapsIn(s->intValue(k));
        else if (k == "windows.gapsOut")
            stage->setGapsOut(s->intValue(k));
        else if (k == "windows.rounding")
            stage->setRounding(s->intValue(k));
        else if (k == "windows.border")
            stage->setBorder(s->intValue(k));
    });
    col->addWidget(section(tr("Layout"), stageCard, tr("Drag the gaps and corners right on the picture, or turn the dials.")));

    return page(tr("Windows"), tr("Gaps, corners and borders, shaped by hand."), body,
                tr("Saved now; the windows module will apply it to your desktop when it lands."));
}

QWidget *Pages::glass(Settings *s) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    auto *on = new FoldRow(tr("Glass"), tr("Bars, panels and windows let the wallpaper glow through."));
    bindFold(on->fold(), s, "glass.enabled");
    col->addWidget(on);

    auto *style = new SpecimenPicker;
    style->setAccessibleName(tr("Glass style"));
    style->setMinimumHeight(170);
    style->setOptions({{"frosted", tr("Frosted"), [](QPainter &p, const QRectF &r, bool c) { paintGlassStyle(p, r, c, "frosted"); }},
                       {"liquid", tr("Liquid"), [](QPainter &p, const QRectF &r, bool c) { paintGlassStyle(p, r, c, "liquid"); }},
                       {"clear", tr("Clear"), [](QPainter &p, const QRectF &r, bool c) { paintGlassStyle(p, r, c, "clear"); }}});
    bindPicker(style, s, "glass.style");
    col->addWidget(section(tr("Kind of glass"), style, tr("Liquid glass bends the light at its edges; it costs a little more GPU.")));

    auto *tune = new QWidget;
    auto *row = new QHBoxLayout(tune);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(18);
    auto *preview = new GlassPreview;
    preview->setMinimumHeight(250);
    row->addWidget(preview, 3);
    auto *dials = new QVBoxLayout;
    auto *frost = new DialCard(tr("Frost"));
    bindDial(frost->dial(), s, "glass.blur", QString());
    auto *clarity = new DialCard(tr("Clarity"));
    bindDial(clarity->dial(), s, "glass.opacity", tr("%"));
    dials->addWidget(frost);
    dials->addWidget(clarity);
    row->addLayout(dials, 1);
    const auto refresh = [preview, s] {
        preview->setGlass(s->boolValue("glass.enabled"), s->text("glass.style"), s->intValue("glass.blur"),
                          s->intValue("glass.opacity"));
    };
    refresh();
    QObject::connect(s, &Settings::changed, preview, [refresh](const QString &k) {
        if (k.startsWith("glass."))
            refresh();
    });
    col->addWidget(section(tr("Frost and clarity"), tune, tr("More frost blurs what's behind; more clarity keeps text readable.")));

    return page(tr("Glass"), tr("How much of the wallpaper shows through, and how it bends."), body,
                tr("Saved now; the glass module will apply it to your desktop when it lands."));
}

QWidget *Pages::interface(Settings *s) {
    auto *body = new QWidget;
    auto *col = new QVBoxLayout(body);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    auto *motion = new SpecimenPicker;
    motion->setAccessibleName(tr("Motion"));
    motion->setMinimumHeight(150);
    motion->setOptions({{"full", tr("Full"), [](QPainter &p, const QRectF &r, bool c) { paintMotion(p, r, c, "full"); }},
                        {"reduced", tr("Reduced"), [](QPainter &p, const QRectF &r, bool c) { paintMotion(p, r, c, "reduced"); }},
                        {"off", tr("Off"), [](QPainter &p, const QRectF &r, bool c) { paintMotion(p, r, c, "off"); }}});
    bindPicker(motion, s, "interface.motion");
    col->addWidget(section(tr("Motion"), motion, tr("Full springs and folds; Reduced glides without overshoot; Off jumps straight there.")));

    auto *bursts = new FoldRow(tr("Paper bursts"), tr("A flutter of paper when you fold something on. Only with Full motion."));
    bindFold(bursts->fold(), s, "interface.bursts");
    col->addWidget(bursts);

    return page(tr("Interface"), tr("How Origami itself moves and feels."), body);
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
