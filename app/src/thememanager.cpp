#include "thememanager.h"

#include <QLineEdit>
#include <QMenu>
#include <QToolButton>
#include <QVBoxLayout>

#include "settings.h"
#include "chrome.h"
#include "prismmark.h"

QStringList ThemeManager::hidden() const {
    return m_settings->text("themes.hidden").split(' ', Qt::SkipEmptyParts);
}

ThemeManager::ThemeManager(OrigamiClient *client, Settings *settings, QWidget *parent)
    : QWidget(parent), m_client(client), m_settings(settings) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(12);
    auto *row = new QHBoxLayout;
    m_search = paperField(tr("Search installed themes"), this);
    m_search->setObjectName("themeSearch");
    m_search->setClearButtonEnabled(true);
    row->addWidget(m_search, 1);
    m_restore = new PaperButton(tr("Restore"), false, this);
    row->addWidget(m_restore);
    auto *refresh = new PaperButton(tr("Refresh"), false, this);
    row->addWidget(refresh);
    col->addLayout(row);
    col->addWidget(new Ink(tr("Select a theme to apply it. Use … to manage it. Ctrl + Z restores the previous theme."),
                           12, QFont::Normal, Ink::Soft));
    m_empty = new Ink({}, 14);
    col->addWidget(m_empty);
    m_personal = new Ink({}, 16, QFont::DemiBold);
    m_builtin = new Ink({}, 16, QFont::DemiBold);
    m_userGrid = new TileGrid(this);
    m_systemGrid = new TileGrid(this);
    col->addWidget(m_personal);
    col->addWidget(m_userGrid);
    col->addWidget(m_builtin);
    col->addWidget(m_systemGrid);
    connect(refresh, &PaperButton::clicked, client, &OrigamiClient::refreshThemes);
    connect(m_restore, &PaperButton::clicked, this, [this] {
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        for (const auto &id : m_client->themes().archived)
            menu->addAction(id, this, [this, id] { archive(id, false); });
        const auto ids = hidden();
        if (!ids.isEmpty())
            menu->addSection(tr("Hidden Omarchy themes"));
        for (const auto &id : ids)
            menu->addAction(id, this, [this, id] {
                auto list = hidden();
                list.removeAll(id);
                m_settings->set("themes.hidden", list.join(' '));
                m_search->clear();
            });
        menu->popup(m_restore->mapToGlobal(m_restore->rect().bottomLeft()));
    });
    connect(settings, &Settings::changed, this, [this](const QString &key) {
        if (key == "themes.hidden")
            rebuild();
    });
    connect(m_search, &QLineEdit::textChanged, this, &ThemeManager::rebuild);
    connect(client, &OrigamiClient::themesChanged, this, &ThemeManager::rebuild);
    connect(client, &OrigamiClient::statusChanged, this, [this] {
        if (m_client->status() != OrigamiClient::Status::Ready)
            m_busy = false;
        sync();
    });
    connect(client, &OrigamiClient::archiveFinished, this, [this](const QString &error) {
        m_busy = false;
        sync();
        emit said(error.isEmpty() ? tr("Theme library updated.") : error, !error.isEmpty());
    });
    connect(client, &OrigamiClient::themeForked, this, [this](const QString &id, bool ok, const QString &error) {
        m_busy = false;
        sync();
        if (ok) {
            m_search->clear();
            emit edit(id);
        } else {
            emit said(error, true);
        }
    });
    rebuild();
}

void ThemeManager::archive(const QString &id, bool remove) {
    if (m_busy || !m_client->applying().isEmpty())
        return;
    m_busy = true;
    sync();
    m_client->setThemeArchived(id, remove);
}

void ThemeManager::sync() {
    const bool ready = m_client->status() == OrigamiClient::Status::Ready;
    const bool idle = ready && !m_busy && m_client->applying().isEmpty();
    m_userGrid->setEnabled(idle);
    m_systemGrid->setEnabled(idle);
    m_restore->setEnabled(idle);
    m_restore->setVisible(!m_client->themes().archived.isEmpty() || !hidden().isEmpty());
    m_empty->setVisible(!ready || (m_userGrid->tiles().isEmpty() && m_systemGrid->tiles().isEmpty()));
    m_empty->setText(!ready ? tr("Waiting for origamid…") : m_client->themes().list.isEmpty()
                      ? tr("No installed themes found.") : tr("No themes match your search."));
}

void ThemeManager::rebuild() {
    m_userGrid->clear();
    m_systemGrid->clear();
    const QString query = m_search->text().trimmed();
    const auto excluded = hidden();
    for (const auto &theme : m_client->themes().list) {
        const bool active = theme.current || theme.id == m_client->themes().current;
        if (!theme.user && !active && excluded.contains(theme.id))
            continue;
        if (!theme.name.contains(query, Qt::CaseInsensitive) && !theme.id.contains(query, Qt::CaseInsensitive))
            continue;
        OrigamiClient::CatalogTheme data;
        data.id = data.slug = theme.id;
        data.name = theme.name;
        data.colors = theme.colors;
        data.preview = theme.preview;
        auto *tile = new CatalogTile(data);
        tile->setLocal(theme.light, theme.id == m_client->applying());
        tile->setInUse(theme.current);
        tile->setAccessibleName(theme.name);
        auto *layout = new QHBoxLayout(tile);
        layout->setContentsMargins(12, 10, 12, 0);
        auto *more = new QToolButton(tile);
        more->setText(QStringLiteral("…"));
        more->setAccessibleName(tr("Manage %1").arg(theme.name));
        more->setFixedSize(32, 26);
        more->setStyleSheet("QToolButton { background: rgba(0,0,0,170); color: white; border-radius: 6px; }"
                            "QToolButton:hover, QToolButton:focus { border: 1px solid white; }"
                            "QToolButton::menu-indicator { image: none; }");
        layout->addWidget(more, 0, Qt::AlignTop | Qt::AlignRight);
        auto *menu = new QMenu(more);
        more->setMenu(menu);
        more->setPopupMode(QToolButton::InstantPopup);
        const QString id = theme.id;
        connect(tile, &WallTile::picked, this, [this, id] {
            if (!m_busy && m_client->applying().isEmpty() && id != m_client->themes().current)
                m_client->setTheme(id);
        });
        tile->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(tile, &QWidget::customContextMenuRequested, menu, [tile, menu](QPoint pos) {
            menu->popup(tile->mapToGlobal(pos));
        });
        menu->addAction(tr("Open in Studio"), this, [this, id] { emit edit(id); });
        menu->addAction(tr("Duplicate and edit"), this, [this, id] {
            m_busy = true;
            sync();
            m_client->forkTheme(id, {});
        });
        if (theme.user) {
            auto *action = menu->addAction(tr("Archive"), this, [this, id] { archive(id, true); });
            action->setEnabled(!active);
        } else {
            auto *action = menu->addAction(tr("Hide from Installed"), this, [this, id] {
                auto list = hidden();
                if (!list.contains(id))
                    m_settings->set("themes.hidden", (list << id).join(' '));
            });
            action->setEnabled(!active);
        }
        (theme.user ? m_userGrid : m_systemGrid)->add(tile);
    }
    const auto personal = m_userGrid->tiles().size();
    const auto builtin = m_systemGrid->tiles().size();
    m_personal->setText(tr("Your themes (%1)").arg(personal));
    m_builtin->setText(tr("Omarchy themes (%1)").arg(builtin));
    m_personal->setVisible(personal > 0);
    m_userGrid->setVisible(personal > 0);
    m_builtin->setVisible(builtin > 0);
    m_systemGrid->setVisible(builtin > 0);
    sync();
}
