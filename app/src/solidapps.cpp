#include "solidapps.h"

#include <QHBoxLayout>
#include <QLineEdit>
#include <QRegularExpression>
#include <QVBoxLayout>

#include "displaymanager.h"
#include "origamiclient.h"
#include "prismmark.h"
#include "settings.h"
#include "wallpaperpage.h"

SolidApps::SolidApps(Settings *settings, OrigamiClient *client, QWidget *parent)
    : Card(parent), m_settings(settings), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(18, 14, 18, 14);
    col->setSpacing(8);
    col->addWidget(new Ink(tr("Other apps"), 14, QFont::DemiBold));
    m_empty = new Ink(tr("None yet: image editors and anything where colour matters are good ones."), 13,
                      QFont::Normal, Ink::Soft);
    m_empty->setWordWrap(true);
    col->addWidget(m_empty);
    m_list = new QVBoxLayout;
    m_list->setSpacing(4);
    col->addLayout(m_list);

    auto *adding = new QHBoxLayout;
    adding->setSpacing(10);
    adding->setContentsMargins(0, 6, 0, 0);
    m_open = new PaperDropdown(this);
    m_open->setAccessibleName(tr("Add an open app"));
    adding->addWidget(m_open, 1);
    m_field = paperField(tr("Or type its class"), this);
    adding->addWidget(m_field, 1);
    col->addLayout(adding);
    connect(m_open, &PaperDropdown::picked, this, [this](const QString &id) {
        if (!id.isEmpty())
            add(id);
    });
    connect(m_field, &QLineEdit::returnPressed, this, [this] {
        add(m_field->text().trimmed());
        m_field->clear();
    });
    connect(settings, &Settings::changed, this, [this](const QString &k) {
        if (k == "glass.solid")
            refresh();
    });
    connect(client, &OrigamiClient::stateChanged, this, &SolidApps::refreshOpen);
    refresh();
}

QStringList SolidApps::apps() const {
    return m_settings->text("glass.solid").split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

void SolidApps::add(const QString &app) {
    static const QRegularExpression plain(QStringLiteral("^[A-Za-z0-9._-]{1,80}$"));
    if (!plain.match(app).hasMatch() || apps().contains(app))
        return;
    m_settings->set("glass.solid", (apps() << app).join(QLatin1Char(' ')));
}

void SolidApps::remove(const QString &app) {
    QStringList list = apps();
    list.removeAll(app);
    m_settings->set("glass.solid", list.join(QLatin1Char(' ')));
}

PaperButton *SolidApps::removeButton(const QString &app) const {
    for (const auto &r : m_rows)
        if (r.first == app)
            return r.second;
    return nullptr;
}

void SolidApps::refresh() {
    // Later, not now: this runs inside a Remove button's own click.
    const auto drop = [](QWidget *w) {
        if (w) {
            w->hide();
            w->deleteLater();
        }
    };
    while (QLayoutItem *item = m_list->takeAt(0)) {
        if (QLayout *l = item->layout())
            while (QLayoutItem *inner = l->takeAt(0)) {
                drop(inner->widget());
                delete inner;
            }
        drop(item->widget());
        delete item;
    }
    m_rows.clear();
    for (const QString &app : apps()) {
        auto *row = new QHBoxLayout;
        auto *name = new Ink(app, 13);
        row->addWidget(name, 1);
        auto *remove = new PaperButton(tr("Remove"), false, this);
        remove->setAccessibleName(tr("Remove %1").arg(app));
        row->addWidget(remove);
        connect(remove, &PaperButton::clicked, this, [this, app] { this->remove(app); });
        m_list->addLayout(row);
        m_rows << qMakePair(app, remove);
    }
    m_empty->setVisible(m_rows.isEmpty());
    refreshOpen();
}

void SolidApps::refreshOpen() {
    QList<PaperDropdown::Item> items{{QString(), tr("Add an open app"), QString()}};
    QStringList seen = apps();
    for (const auto &w : m_client->state().windows) {
        if (w.appId.isEmpty() || seen.contains(w.appId))
            continue;
        seen << w.appId;
        items.append({w.appId, w.appId, w.title});
    }
    m_open->setItems(items);
    m_open->setCurrent(QString());
}
