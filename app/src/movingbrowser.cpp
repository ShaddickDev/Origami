#include "movingbrowser.h"

#include <QHBoxLayout>
#include <QLineEdit>
#include <QVBoxLayout>

#include "chrome.h"
#include "displaymanager.h"
#include "prismmark.h"
#include "wallpaperpage.h"

MovingBrowser::MovingBrowser(OrigamiClient *client, Kind kind, QWidget *parent)
    : QWidget(parent), m_client(client), m_kind(kind),
      m_provider(kind == Still ? QStringLiteral("openverse") : QStringLiteral("motionbgs")) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(12);

    auto *row = new QHBoxLayout;
    row->setSpacing(12);
    m_field = paperField(kind == Still ? tr("Search pictures") : tr("Search moving wallpapers"), this);
    row->addWidget(m_field, 1);
    m_providers = new ChipRow(this);
    if (kind == Still)
        m_providers->setChips({{"openverse", tr("Openverse")}, {"pexelsphoto", tr("Pexels")}});
    else
        m_providers->setChips({{"motionbgs", tr("MotionBGs")}, {"pexels", tr("Pexels")}});
    m_providers->setCurrent(m_provider);
    m_providers->setAccessibleName(tr("Where from"));
    row->addWidget(m_providers);
    col->addLayout(row);
    connect(m_field, &QLineEdit::returnPressed, this, [this] { search(); });
    connect(m_providers, &ChipRow::picked, this, [this](const QString &id) {
        m_provider = id;
        m_providers->setCurrent(id);
        m_results->clear();
        m_more->setVisible(false);
        refreshKey();
        search();
    });

    // Pexels' key: kept by origamid for the user alone, never shown again.
    m_keyRow = new QWidget(this);
    auto *keyRow = new QHBoxLayout(m_keyRow);
    keyRow->setContentsMargins(0, 0, 0, 0);
    keyRow->setSpacing(12);
    m_key = paperField(tr("Pexels API key, free from pexels.com/api"), m_keyRow);
    m_key->setEchoMode(QLineEdit::Password);
    keyRow->addWidget(m_key, 1);
    auto *keep = new PaperButton(tr("Save"), true, m_keyRow);
    keep->setObjectName("savePexelsKey");
    keyRow->addWidget(keep);
    col->addWidget(m_keyRow);
    connect(keep, &PaperButton::clicked, this, [this] {
        m_client->setPexelsKey(m_key->text());
        m_key->clear();
    });
    connect(m_client, &OrigamiClient::pexelsKeyChanged, this, [this] {
        refreshKey();
        if (needsPexels() && m_client->hasPexelsKey() && isVisible())
            search();
    });

    m_status = new Ink(QString(), 12, QFont::Normal, Ink::Soft);
    m_status->setWordWrap(true);
    col->addWidget(m_status);
    m_results = new TileGrid(this);
    col->addWidget(m_results);
    auto *moreRow = new QHBoxLayout;
    moreRow->addStretch(1);
    m_more = new PaperButton(tr("More"), false, this);
    m_more->setVisible(false);
    moreRow->addWidget(m_more);
    moreRow->addStretch(1);
    col->addLayout(moreRow);
    connect(m_more, &PaperButton::clicked, this, [this] { search(m_page + 1); });

    connect(m_client, &OrigamiClient::movingFound, this, &MovingBrowser::found);
    connect(m_client, &OrigamiClient::movingProblem, this, [this](const QString &provider, const QString &error) {
        if (!provider.isEmpty() && provider != m_provider)
            return;
        m_status->setText(error);
        m_more->setVisible(false);
    });
    connect(m_client, &OrigamiClient::wallpaperSet, this, [this](const QString &id, bool ok, const QString &error) {
        if (!id.startsWith(m_provider + "-"))
            return;
        // Openverse's ids have dashes of their own.
        if (WallTile *t = m_results->tile(id.mid(m_provider.size() + 1)))
            t->setBusy(false);
        if (ok) {
            for (WallTile *t : m_results->tiles())
                t->setCurrent(m_provider + "-" + t->id() == id);
            emit said(m_kind == Still ? tr("It's your background now.") : tr("It's your background now, moving."), false);
        } else {
            emit said(error, true);
        }
    });
    refreshKey();
}

void MovingBrowser::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    if (!m_searched)
        search();
}

void MovingBrowser::refreshKey() {
    m_keyRow->setVisible(needsPexels() && !m_client->hasPexelsKey());
}

void MovingBrowser::search(int page) {
    m_searched = true;
    m_page = page;
    m_status->setText(tr("Looking…"));
    m_client->searchMoving(m_provider, m_field->text().trimmed(), page);
}

void MovingBrowser::found(const QString &provider, const QList<OrigamiClient::MovingClip> &clips, bool more) {
    if (provider != m_provider)
        return;
    if (!more)
        m_results->clear();
    for (const auto &c : clips) {
        if (c.provider != m_provider)
            continue;
        auto *t = new WallTile(c.id, c.thumb);
        t->setCaption(c.title);
        t->setSaved(!c.saved.isEmpty());
        connect(t, &WallTile::picked, this, [this, t, p = c.provider, id = c.id] {
            if (!m_client->settingWallpaper().isEmpty())
                return;
            t->setBusy(true);
            m_client->setMoving(p, id);
        });
        m_results->add(t);
    }
    const int shown = int(m_results->tiles().size());
    QString where;
    if (m_provider == "pexels")
        where = tr("From Pexels Videos, free to use. Pick one: it downloads once, then plays.");
    else if (m_provider == "motionbgs")
        where = tr("From MotionBGs, read from its pages, so this can stop working if the site changes. "
                   "Pick one: it downloads once, then plays.");
    else if (m_provider == "pexelsphoto")
        where = tr("From Pexels Photos, free to use. Pick one and it's your background.");
    else
        where = tr("From Openverse: openly licensed pictures from Wikimedia Commons, Flickr and other collections. "
                   "Each says who made it and its licence.");
    m_status->setText(shown == 0 ? tr("Nothing found. Try other words.") : where);
    m_more->setVisible(!clips.isEmpty());
}
