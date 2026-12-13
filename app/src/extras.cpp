#include "extras.h"

#include <QHBoxLayout>
#include <QLineEdit>
#include <QRegularExpression>
#include <QVBoxLayout>

#include "displaymanager.h"
#include "foldswitch.h"
#include "prismmark.h"
#include "wallpaperpage.h"

static QWidget *labelled(const QString &label, QWidget *field, QWidget *parent) {
    auto *row = new QWidget(parent);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(14);
    auto *ink = new Ink(label, 13, QFont::DemiBold);
    ink->setMinimumWidth(120);
    h->addWidget(ink);
    h->addWidget(field, 1);
    return row;
}

AroundTheme::AroundTheme(OrigamiClient *client, QWidget *parent) : QWidget(parent), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(10);
    m_font = new PaperDropdown(this);
    m_font->setAccessibleName(tr("Monospace font"));
    m_icons = new PaperDropdown(this);
    m_icons->setAccessibleName(tr("Icon set"));
    col->addWidget(labelled(tr("Font"), m_font, this));
    col->addWidget(labelled(tr("Icons"), m_icons, this));
    for (auto [kind, box] : {std::pair{QStringLiteral("font"), m_font}, std::pair{QStringLiteral("icons"), m_icons}}) {
        connect(box, &PaperDropdown::picked, this, [this, kind](const QString &name) {
            if (!name.isEmpty())
                m_client->setChoice(kind, name);
        });
    }
    connect(client, &OrigamiClient::choiceFound, this, [this](const QString &kind, const OrigamiClient::Choice &c) {
        PaperDropdown *box = kind == "font" ? m_font : m_icons;
        QList<PaperDropdown::Item> items;
        for (const QString &o : c.options)
            items.append({o, o, QString()});
        box->setItems(items);
        box->setCurrent(c.current);
    });
    connect(client, &OrigamiClient::choiceDone, this, [this](const QString &kind, bool ok, const QString &error) {
        if (ok)
            emit said(kind == "font" ? tr("Terminals and editors use the new font.") : tr("Apps show the new icons."), false);
        else
            emit said(error, true);
    });
    client->refreshChoice("font");
    client->refreshChoice("icons");
}

DayAndNight::DayAndNight(Settings *settings, OrigamiClient *client, QWidget *parent)
    : QWidget(parent), m_settings(settings), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(10);
    auto *on = new FoldRow(tr("Day and night themes"),
                           tr("Puts on one theme in the morning and another in the evening. A theme you pick "
                              "by hand stays until the next turn."));
    on->fold()->setChecked(settings->boolValue("themes.timeOfDay"));
    connect(on->fold(), &FoldSwitch::toggled, this, [settings](bool v) { settings->set("themes.timeOfDay", v); });
    col->addWidget(on);

    m_details = new QWidget(this);
    auto *d = new QVBoxLayout(m_details);
    d->setContentsMargins(0, 0, 0, 0);
    d->setSpacing(10);
    static const QRegularExpression time(QStringLiteral("^([01]\\d|2[0-3]):[0-5]\\d$"));
    const auto timeField = [this, settings](const QString &key) {
        QLineEdit *f = paperField(tr("hh:mm"), m_details);
        f->setText(settings->text(key));
        f->setMaximumWidth(110);
        connect(f, &QLineEdit::editingFinished, this, [f, settings, key] {
            if (time.match(f->text().trimmed()).hasMatch())
                settings->set(key, f->text().trimmed());
            else
                f->setText(settings->text(key));
        });
        return f;
    };
    for (auto [period, key, label] : {std::tuple{QStringLiteral("day"), QStringLiteral("themes.dayStarts"), tr("Day theme")},
                                      std::tuple{QStringLiteral("night"), QStringLiteral("themes.nightStarts"), tr("Night theme")}}) {
        auto *box = new PaperDropdown(m_details);
        box->setAccessibleName(label);
        auto *row = new QWidget(m_details);
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(12);
        h->addWidget(box, 1);
        h->addWidget(new Ink(tr("from"), 13, QFont::Normal, Ink::Soft));
        QLineEdit *starts = timeField(key);
        h->addWidget(starts);
        d->addWidget(labelled(label, row, m_details));
        connect(box, &PaperDropdown::picked, this, [settings, period](const QString &id) { settings->set("themes." + period, id); });
        (period == "day" ? m_day : m_night) = box;
        (period == "day" ? m_dayStarts : m_nightStarts) = starts;
    }
    col->addWidget(m_details);
    m_details->setVisible(settings->boolValue("themes.timeOfDay"));
    connect(settings, &Settings::changed, this, [this, on](const QString &k) {
        if (k == "themes.timeOfDay") {
            on->fold()->setChecked(m_settings->boolValue(k));
            m_details->setVisible(m_settings->boolValue(k));
        } else if (k == "themes.day") {
            m_day->setCurrent(m_settings->text(k));
        } else if (k == "themes.night") {
            m_night->setCurrent(m_settings->text(k));
        } else if (k == "themes.dayStarts") {
            m_dayStarts->setText(m_settings->text(k));
        } else if (k == "themes.nightStarts") {
            m_nightStarts->setText(m_settings->text(k));
        }
    });
    connect(client, &OrigamiClient::themesChanged, this, &DayAndNight::refreshThemes);
    refreshThemes();
}

void DayAndNight::refreshThemes() {
    QList<PaperDropdown::Item> items{{QString(), tr("Keep the theme as it is"), QString()}};
    for (const auto &t : m_client->themes().list)
        items.append({t.id, t.name, t.light ? tr("Light") : tr("Dark")});
    m_day->setItems(items);
    m_night->setItems(items);
    m_day->setCurrent(m_settings->text("themes.day"));
    m_night->setCurrent(m_settings->text("themes.night"));
}

Slideshow::Slideshow(Settings *settings, QWidget *parent) : QWidget(parent) {
    auto *row = new QVBoxLayout(this);
    auto *source = new ChipRow(this);
    source->setObjectName("slideSource");
    source->setAccessibleName(tr("Slideshow source"));
    source->setChips({{"theme", tr("Current theme")}, {"library", tr("Library")}, {"favourites", tr("Favourites")}});
    source->setCurrent(settings->text("wallpapers.source"));
    row->addWidget(source, 0, Qt::AlignLeft);
    connect(source, &ChipRow::picked, this, [settings](const QString &id) { settings->set("wallpapers.source", id); });
    connect(settings, &Settings::changed, source, [settings, source](const QString &key) {
        if (key == "wallpapers.source") source->setCurrent(settings->text(key));
    });
    row->setContentsMargins(0, 0, 0, 0);
    m_every = new ChipRow(this);
    m_every->setAccessibleName(tr("Next background"));
    m_every->setChips({{"0", tr("Off")}, {"15", tr("Every 15 minutes")}, {"60", tr("Every hour")}, {"1440", tr("Every day")}});
    m_every->setCurrent(QString::number(settings->intValue("wallpapers.slideshow")));
    row->addWidget(m_every, 0, Qt::AlignLeft);
    row->addStretch(1);
    connect(m_every, &ChipRow::picked, this, [this, settings](const QString &id) {
        m_every->setCurrent(id);
        settings->set("wallpapers.slideshow", id.toInt());
    });
    connect(settings, &Settings::changed, this, [this, settings](const QString &k) {
        if (k == "wallpapers.slideshow")
            m_every->setCurrent(QString::number(settings->intValue(k)));
    });
}

ProfileList::ProfileList(OrigamiClient *client, QWidget *parent) : QWidget(parent), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(10);
    auto *top = new QHBoxLayout;
    top->setSpacing(12);
    m_name = paperField(tr("Name this setup"), this);
    m_name->setMaxLength(48);
    top->addWidget(m_name, 1);
    auto *save = new PaperButton(tr("Save"), true, this);
    save->setObjectName("saveProfile");
    top->addWidget(save);
    col->addLayout(top);
    const auto doSave = [this] {
        const QString n = m_name->text().trimmed();
        if (n.isEmpty())
            return;
        m_client->saveProfile(n);
        m_name->clear();
    };
    connect(save, &PaperButton::clicked, this, doSave);
    connect(m_name, &QLineEdit::returnPressed, this, doSave);
    m_rows = new QWidget(this);
    new QVBoxLayout(m_rows);
    m_rows->layout()->setContentsMargins(0, 0, 0, 0);
    m_rows->layout()->setSpacing(8);
    col->addWidget(m_rows);
    connect(client, &OrigamiClient::profilesChanged, this, &ProfileList::refresh);
    connect(client, &OrigamiClient::profileDone, this,
            [this](const QString &what, const QString &name, bool ok, const QString &error) {
                if (!ok)
                    emit said(error, true);
                else if (what == "save")
                    emit said(tr("Saved this setup as %1.").arg(name), false);
                else if (what == "load")
                    emit said(tr("%1 is on.").arg(name), false);
            });
    client->refreshProfiles();
    refresh();
}

void ProfileList::refresh() {
    while (QLayoutItem *item = m_rows->layout()->takeAt(0)) {
        if (item->widget())
            item->widget()->deleteLater();
        delete item;
    }
    if (m_client->profiles().isEmpty()) {
        m_rows->layout()->addWidget(new Ink(tr("No profiles yet."), 13, QFont::Normal, Ink::Soft));
        return;
    }
    for (const QString &name : m_client->profiles()) {
        auto *row = new Card(m_rows);
        auto *h = new QHBoxLayout(row);
        h->setContentsMargins(16, 10, 12, 10);
        h->setSpacing(10);
        h->addWidget(new Ink(name, 14, QFont::DemiBold), 1);
        auto *load = new PaperButton(tr("Put on"), true, row);
        load->setObjectName("load:" + name);
        auto *forget = new PaperButton(tr("Forget"), false, row);
        forget->setObjectName("forget:" + name);
        h->addWidget(load);
        h->addWidget(forget);
        connect(load, &PaperButton::clicked, this, [this, name] { m_client->loadProfile(name); });
        connect(forget, &PaperButton::clicked, this, [this, name] { m_client->forgetProfile(name); });
        m_rows->layout()->addWidget(row);
    }
}
