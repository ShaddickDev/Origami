#include "liquidcard.h"

#include <QHBoxLayout>
#include <QVBoxLayout>

#include "origamiclient.h"
#include "prismmark.h"

LiquidCard::LiquidCard(OrigamiClient *client, QWidget *parent) : Card(parent), m_client(client) {
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(18, 14, 18, 14);
    row->setSpacing(16);
    auto *col = new QVBoxLayout;
    col->setSpacing(4);
    m_title = new Ink(QString(), 14, QFont::DemiBold);
    m_about = new Ink(QString(), 13, QFont::Normal, Ink::Soft);
    m_about->setWordWrap(true);
    col->addWidget(m_title);
    col->addWidget(m_about);
    row->addLayout(col, 1);
    m_rebuild = new PaperButton(QString(), false, this);
    row->addWidget(m_rebuild, 0, Qt::AlignVCenter);
    connect(m_rebuild, &PaperButton::clicked, this, [this] {
        if (!m_client->liquid().rebuilding)
            m_client->rebuildLiquid();
    });
    connect(client, &OrigamiClient::liquidChanged, this, &LiquidCard::refresh);
    connect(client, &OrigamiClient::liquidRebuilt, this, [this](bool ok, const QString &error) {
        if (ok)
            emit said(tr("Origami Liquid is rebuilt for this Hyprland"), false);
        else
            emit said(error, true);
    });
    refresh();
}

QString LiquidCard::text() const { return m_title->text() + QLatin1Char('\n') + m_about->text(); }

void LiquidCard::refresh() {
    const auto &l = m_client->liquid();
    // Hidden until origamid answers; shown again only inside its page, never
    // as a window of its own.
    if (l.state.isEmpty())
        hide();
    else if (isHidden() && parentWidget())
        show();
    QString title, about, button;
    const QString frost = tr("Until then, Liquid shows as a bright frost.");
    if (l.rebuilding) {
        title = tr("Rebuilding Origami Liquid…");
        about = tr("For Hyprland %1. This takes a minute; glass comes back with it when it's done.").arg(l.installed);
    } else if (l.state == "ready") {
        title = tr("Origami Liquid is ready");
        about = tr("Built for the Hyprland you're running (%1). When Hyprland updates, Origami rebuilds it.").arg(l.running);
    } else if (l.state == "missing") {
        title = tr("Origami Liquid isn't built");
        about = frost;
        button = tr("Build it");
    } else if (l.state == "stale") {
        title = tr("Origami Liquid is paused");
        about = tr("It was built for Hyprland %1, but %2 is running. %3").arg(l.builtFor, l.running, frost);
        button = tr("Rebuild for %1").arg(l.running);
    } else if (l.state == "restart") {
        title = tr("Hyprland was updated");
        about = tr("Hyprland %1 is installed, but this session still runs %2. Log out and back in, and Origami "
                   "rebuilds Liquid for the new one.")
                    .arg(l.installed, l.running);
    } else {
        title = tr("Origami Liquid's Hyprland isn't known");
        about = tr("It pauses itself if it doesn't match the Hyprland running. Rebuilding makes sure it does.");
        button = tr("Rebuild");
    }
    if (!button.isEmpty() && !l.canRebuild) {
        about += QLatin1Char(' ') + tr("It can't be built here: this needs %1.").arg(l.missing.join(tr(", ")));
        button.clear();
    }
    m_title->setText(title);
    m_about->setText(about);
    m_rebuild->setText(button);
    m_rebuild->setVisible(!button.isEmpty());
}
