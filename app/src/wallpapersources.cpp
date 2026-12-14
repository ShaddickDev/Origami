#include "wallpapersources.h"

#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QUrl>
#include <QVBoxLayout>

#include "chrome.h"
#include "displaymanager.h"
#include "foldswitch.h"
#include "home.h"
#include "prismmark.h"
#include "style.h"

namespace {

class DiscoverTile final : public QWidget {
public:
    DiscoverTile(const OrigamiClient::DiscoverItem &item, std::function<void()> onClick, QWidget *parent = nullptr)
        : QWidget(parent), m_item(item), m_click(std::move(onClick)) {
        setMinimumSize(188, 128);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setCursor(Qt::PointingHandCursor);
        setMouseTracking(true);
        connect(&Thumbs::get(), &Thumbs::loaded, this, [this](const QString &path) {
            if (path == m_item.thumb)
                update();
        });
    }

    QSize sizeHint() const override { return {210, 134}; }

protected:
    void paintEvent(QPaintEvent *) override {
        const Style &st = Style::get();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        const qreal rad = st.radius();
        QPainterPath clip;
        clip.addRoundedRect(r, rad, rad);
        p.setClipPath(clip);
        p.fillRect(r, st.paper());

        const QImage img = m_item.thumb.isEmpty() ? QImage() : Thumbs::get().image(m_item.thumb);
        if (!img.isNull()) {
            const QSizeF cover = QSizeF(img.size()).scaled(r.size(), Qt::KeepAspectRatioByExpanding);
            p.drawImage(QRectF(r.center().x() - cover.width() / 2, r.center().y() - cover.height() / 2,
                               cover.width(), cover.height()), img);
        } else {
            st.prismLight(p, r);
        }

        // Bottom caption gradient + source badge
        QLinearGradient shade(r.left(), r.bottom() - 44, r.left(), r.bottom());
        shade.setColorAt(0.0, QColor(0, 0, 0, 0));
        shade.setColorAt(1.0, QColor(0, 0, 0, 178));
        p.fillRect(QRectF(r.left(), r.bottom() - 44, r.width(), 44), shade);

        p.setFont(st.font(10, QFont::DemiBold));
        const QString badge = m_item.sourceName + (m_item.media == "moving" ? QStringLiteral(" · Video") : QString());
        const QFontMetricsF fm(p.font());
        const qreal bw = qMin(r.width() - 16, fm.horizontalAdvance(badge) + 14);
        const QRectF badgeRect(r.left() + 8, r.top() + 8, bw, 20);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(15, 18, 24, 175));
        p.drawRoundedRect(badgeRect, 10, 10);
        p.setPen(QColor("#ffffff"));
        p.drawText(badgeRect.adjusted(6, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   fm.elidedText(badge, Qt::ElideRight, bw - 12));

        if (!m_item.saved.isEmpty()) {
            const QRectF savedPill(r.right() - 56, r.top() + 8, 48, 20);
            p.setBrush(st.accent());
            p.drawRoundedRect(savedPill, 10, 10);
            p.setPen(st.onAccent());
            p.drawText(savedPill, Qt::AlignCenter, QStringLiteral("Saved"));
        }

        p.setPen(QColor("#ffffff"));
        p.setFont(st.font(11, QFont::DemiBold));
        const QString caption = m_item.title.isEmpty()
                                    ? (m_item.width > 0 ? QStringLiteral("%1 × %2").arg(m_item.width).arg(m_item.height) : m_item.id)
                                    : m_item.title;
        p.drawText(QRectF(r.left() + 8, r.bottom() - 24, r.width() - 16, 18),
                   Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetricsF(p.font()).elidedText(caption, Qt::ElideRight, r.width() - 16));

        p.setClipping(false);
        p.setPen(QPen(m_hover ? st.accent() : Style::alpha(st.ink(), 0.20), m_hover ? 1.8 : 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, rad, rad);
    }

    void enterEvent(QEnterEvent *) override {
        m_hover = true;
        update();
    }
    void leaveEvent(QEvent *) override {
        m_hover = false;
        update();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && rect().contains(e->pos()) && m_click)
            m_click();
    }

private:
    OrigamiClient::DiscoverItem m_item;
    std::function<void()> m_click;
    bool m_hover = false;
};

} // namespace

// ============================================================================
// WallpaperSourcesView — Dedicated Aggregators Manager
// ============================================================================

WallpaperSourcesView::WallpaperSourcesView(OrigamiClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    auto *intro = new Ink(tr("Turn wallpaper aggregators on or off, manage API keys, test connections, or add your own folders and feeds."),
                          13, QFont::Normal, Ink::Soft, this);
    intro->setWordWrap(true);
    col->addWidget(intro);

    auto *listHost = new QWidget(this);
    m_listLayout = new QVBoxLayout(listHost);
    m_listLayout->setContentsMargins(0, 0, 0, 0);
    m_listLayout->setSpacing(10);
    col->addWidget(listHost);

    // Add custom aggregator card
    auto *addCard = new Card(this);
    auto *addCol = new QVBoxLayout(addCard);
    addCol->setContentsMargins(16, 14, 16, 14);
    addCol->setSpacing(10);
    addCol->addWidget(new Ink(tr("Add a custom aggregator"), 14, QFont::DemiBold, Ink::Strong, addCard));
    addCol->addWidget(new Ink(tr("Point Origami at a local wallpaper folder or an HTTPS JSON/RSS image feed."),
                              12, QFont::Normal, Ink::Soft, addCard));

    auto *topRow = new QHBoxLayout;
    topRow->setSpacing(8);
    m_customName = new QLineEdit(addCard);
    m_customName->setPlaceholderText(tr("Aggregator name (e.g. My Wallpapers or NASA APOD)"));
    topRow->addWidget(m_customName, 1);

    m_customKind = new ChipRow(addCard);
    m_customKind->setAccessibleName(tr("Custom aggregator type"));
    m_customKind->setChips({{"folder", tr("Local folder")}, {"feed", tr("HTTPS feed")}});
    m_customKind->setCurrent("folder");
    topRow->addWidget(m_customKind);
    addCol->addLayout(topRow);

    auto *locRow = new QHBoxLayout;
    locRow->setSpacing(8);
    m_customLoc = new QLineEdit(addCard);
    m_customLoc->setPlaceholderText(QStringLiteral("~/Pictures/Wallpapers"));
    locRow->addWidget(m_customLoc, 1);

    m_browseBtn = new PaperButton(tr("Browse folder"), false, addCard);
    connect(m_browseBtn, &PaperButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Choose wallpaper folder"), QDir::homePath());
        if (!dir.isEmpty())
            m_customLoc->setText(dir);
    });
    locRow->addWidget(m_browseBtn);

    auto *addBtn = new PaperButton(tr("Add aggregator"), true, addCard);
    connect(addBtn, &PaperButton::clicked, this, [this] {
        const QString name = m_customName->text().trimmed();
        const QString loc = m_customLoc->text().trimmed();
        if (name.isEmpty() || loc.isEmpty()) {
            emit said(tr("Enter both a name and a folder path or HTTPS feed URL."), true);
            return;
        }
        m_client->addCustomSource(name, m_customKind->current(), loc);
        m_customName->clear();
        m_customLoc->clear();
    });
    locRow->addWidget(addBtn);
    addCol->addLayout(locRow);

    connect(m_customKind, &ChipRow::picked, this, [this](const QString &k) {
        const bool isFolder = (k == "folder");
        m_browseBtn->setVisible(isFolder);
        m_customLoc->setPlaceholderText(isFolder ? QStringLiteral("~/Pictures/Wallpapers")
                                                 : QStringLiteral("https://example.com/wallpapers.json"));
    });
    col->addWidget(addCard);

    connect(m_client, &OrigamiClient::sourcesChanged, this, &WallpaperSourcesView::rebuild);
    connect(m_client, &OrigamiClient::sourceActionDone, this, [this](bool ok, const QString &err) {
        if (!ok && !err.isEmpty())
            emit said(err, true);
    });
    connect(m_client, &OrigamiClient::sourceTested, this, [this](const OrigamiClient::SourceHealth &h) {
        const QString text = h.ok
                                 ? tr("%1 (%2 ms)").arg(h.message).arg(h.latencyMs)
                                 : h.message;
        m_healthText[h.id] = text;
        if (auto *lbl = m_healthLabels.value(h.id))
            lbl->setText(text);
        emit said(text, !h.ok);
    });

    m_client->refreshSources();
    rebuild();
}

void WallpaperSourcesView::rebuild() {
    m_healthLabels.clear();
    while (QLayoutItem *it = m_listLayout->takeAt(0)) {
        if (it->widget())
            it->widget()->deleteLater();
        delete it;
    }

    const auto sources = m_client->wallpaperSources();
    if (sources.isEmpty()) {
        m_listLayout->addWidget(new Ink(tr("Loading wallpaper aggregators…"), 13, QFont::Normal, Ink::Soft, this));
        return;
    }

    for (const auto &src : sources) {
        auto *card = new Card(this);
        auto *cc = new QVBoxLayout(card);
        cc->setContentsMargins(16, 12, 16, 12);
        cc->setSpacing(8);

        // Header: title + tags + Test + Remove (if custom) + Enable toggle
        auto *hdr = new QHBoxLayout;
        hdr->setSpacing(10);
        auto *titleCol = new QVBoxLayout;
        titleCol->setContentsMargins(0, 0, 0, 0);
        titleCol->setSpacing(2);
        const QString kindTag = src.media == "moving" ? tr("Moving") : tr("Stills");
        titleCol->addWidget(new Ink(QStringLiteral("%1  ·  %2 · %3").arg(src.name, kindTag, src.kind.toUpper()),
                                    14, QFont::DemiBold, Ink::Strong, card));
        auto *desc = new Ink(src.description, 12, QFont::Normal, Ink::Soft, card);
        desc->setWordWrap(true);
        titleCol->addWidget(desc);
        hdr->addLayout(titleCol, 1);

        auto *testBtn = new PaperButton(tr("Test"), false, card);
        connect(testBtn, &PaperButton::clicked, this, [this, id = src.id] {
            if (auto *lbl = m_healthLabels.value(id))
                lbl->setText(tr("Testing connection…"));
            m_client->testSource(id);
        });
        hdr->addWidget(testBtn);

        if (src.custom) {
            auto *rmBtn = new PaperButton(tr("Remove"), false, card);
            connect(rmBtn, &PaperButton::clicked, this, [this, id = src.id, name = src.name] {
                m_client->removeCustomSource(id);
                emit said(tr("Removed aggregator %1.").arg(name), false);
            });
            hdr->addWidget(rmBtn);
        }

        auto *sw = new FoldSwitch(card);
        sw->setAccessibleName(src.name);
        sw->setChecked(src.enabled);
        connect(sw, &FoldSwitch::toggled, this, [this, id = src.id](bool on) {
            m_client->setSourceEnabled(id, on);
        });
        hdr->addWidget(sw);
        cc->addLayout(hdr);

        // Status / health line
        QString statusLine = m_healthText.value(src.id);
        if (statusLine.isEmpty()) {
            if (src.authKind == "steam") {
                statusLine = src.hasKey
                    ? tr("Steam account verified (%1) · Wallpaper Engine ready.").arg(src.username)
                    : tr("Requires a signed-in Steam desktop account owning Wallpaper Engine.");
            } else if (src.authKind == "required_key" && !src.hasKey)
                statusLine = tr("Needs a free API key to search.");
            else if (src.hasKey)
                statusLine = src.username.isEmpty() ? tr("API key configured.") : tr("Signed in as %1.").arg(src.username);
            else
                statusLine = tr("No API key required.");
        }
        auto *healthLbl = new Ink(statusLine, 12, QFont::Normal, Ink::Faint, card);
        healthLbl->setWordWrap(true);
        m_healthLabels.insert(src.id, healthLbl);
        cc->addWidget(healthLbl);

        if (src.authKind == "steam") {
            auto *steamRow = new QHBoxLayout;
            steamRow->setSpacing(8);
            auto *installBtn = new PaperButton(tr("Install in Steam"), false, card);
            connect(installBtn, &PaperButton::clicked, this, [] {
                QDesktopServices::openUrl(QUrl(QStringLiteral("steam://install/431960")));
            });
            auto *workshopBtn = new PaperButton(tr("Browse Steam Workshop"), false, card);
            connect(workshopBtn, &PaperButton::clicked, this, [] {
                QDesktopServices::openUrl(QUrl(QStringLiteral("steam://url/SteamWorkshopPage/431960")));
            });
            steamRow->addWidget(installBtn);
            steamRow->addWidget(workshopBtn);
            steamRow->addStretch(1);
            cc->addLayout(steamRow);
        }

        // Credentials row for Wallhaven & Pexels (with Save, Clear key, and signup link!)
        if (src.authKind != "none" && src.authKind != "steam") {
            auto *authRow = new QHBoxLayout;
            authRow->setSpacing(8);
            QLineEdit *userEdit = nullptr;
            if (src.authKind == "optional_user_key") {
                userEdit = new QLineEdit(card);
                userEdit->setPlaceholderText(tr("Username"));
                userEdit->setText(src.username);
                userEdit->setMaximumWidth(150);
                authRow->addWidget(userEdit);
            }
            auto *keyEdit = new QLineEdit(card);
            keyEdit->setEchoMode(QLineEdit::Password);
            keyEdit->setPlaceholderText(src.hasKey ? tr("Key saved — enter a new key to replace")
                                                   : tr("Paste API key"));
            authRow->addWidget(keyEdit, 1);

            auto *saveKey = new PaperButton(tr("Save key"), false, card);
            connect(saveKey, &PaperButton::clicked, this, [this, id = src.id, userEdit, keyEdit] {
                QVariantMap payload;
                if (userEdit)
                    payload["username"] = userEdit->text().trimmed();
                if (!keyEdit->text().trimmed().isEmpty())
                    payload["key"] = keyEdit->text().trimmed();
                m_client->setSourceConfig(id, payload);
                keyEdit->clear();
                emit said(tr("Updated credentials."), false);
            });
            authRow->addWidget(saveKey);

            if (src.hasKey || !src.username.isEmpty()) {
                auto *clearKey = new PaperButton(tr("Clear key"), false, card);
                connect(clearKey, &PaperButton::clicked, this, [this, id = src.id] {
                    m_client->clearSourceCredentials(id);
                    emit said(tr("Cleared saved credentials."), false);
                });
                authRow->addWidget(clearKey);
            }

            if (!src.keyUrl.isEmpty()) {
                auto *getKey = new PaperButton(tr("Get key"), false, card);
                connect(getKey, &PaperButton::clicked, this, [url = src.keyUrl] {
                    QDesktopServices::openUrl(QUrl(url));
                });
                authRow->addWidget(getKey);
            }
            cc->addLayout(authRow);
        }

        // Source-specific option (e.g. Reddit subreddits or Wallhaven default categories)
        if (!src.optionLabel.isEmpty()) {
            auto *optRow = new QHBoxLayout;
            optRow->setSpacing(8);
            optRow->addWidget(new Ink(src.optionLabel, 12, QFont::DemiBold, Ink::Soft, card));
            auto *optEdit = new QLineEdit(src.optionValue, card);
            optRow->addWidget(optEdit, 1);
            auto *saveOpt = new PaperButton(tr("Save"), false, card);
            connect(saveOpt, &PaperButton::clicked, this, [this, id = src.id, optEdit] {
                QVariantMap payload;
                payload["option"] = optEdit->text().trimmed();
                m_client->setSourceConfig(id, payload);
                emit said(tr("Saved aggregator options."), false);
            });
            optRow->addWidget(saveOpt);
            cc->addLayout(optRow);
        }

        m_listLayout->addWidget(card);
    }
}

// ============================================================================
// UnifiedDiscoverView — Unified Multi-Aggregator Search & Preview
// ============================================================================

UnifiedDiscoverView::UnifiedDiscoverView(OrigamiClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(10);

    // 1. Search bar + Filters toggle + Manage aggregators
    auto *top = new QHBoxLayout;
    top->setSpacing(8);
    m_query = new QLineEdit(this);
    m_query->setPlaceholderText(tr("Search wallpapers across your enabled aggregators…"));
    connect(m_query, &QLineEdit::returnPressed, this, [this] { search(false); });
    top->addWidget(m_query, 1);

    auto *go = new PaperButton(tr("Search"), true, this);
    connect(go, &PaperButton::clicked, this, [this] { search(false); });
    top->addWidget(go);

    m_filtersBtn = new PaperButton(tr("Filters"), false, this);
    connect(m_filtersBtn, &PaperButton::clicked, this, [this] {
        m_filtersDrawer->setVisible(!m_filtersDrawer->isVisible());
    });
    top->addWidget(m_filtersBtn);

    auto *manage = new PaperButton(tr("Manage aggregators"), false, this);
    connect(manage, &PaperButton::clicked, this, &UnifiedDiscoverView::openAggregators);
    top->addWidget(manage);
    col->addLayout(top);

    // 2. Single clean row of compact dropdowns (replaces 25+ colliding filter pills)
    auto *quickRow = new QHBoxLayout;
    quickRow->setContentsMargins(0, 0, 0, 0);
    quickRow->setSpacing(10);

    auto *srcWrap = new QWidget(this);
    auto *srcCol = new QVBoxLayout(srcWrap);
    srcCol->setContentsMargins(0, 0, 0, 0);
    srcCol->setSpacing(4);
    srcCol->addWidget(new Ink(tr("Source").toUpper(), 10, QFont::Bold, Ink::Faint, srcWrap));
    m_sourceDrop = new PaperDropdown(srcWrap);
    m_sourceDrop->setAccessibleName(tr("Wallpaper aggregator"));
    m_sourceDrop->setMinimumHeight(38);
    connect(m_sourceDrop, &PaperDropdown::picked, this, [this](const QString &) {
        syncFilterControls();
        search(false);
    });
    srcCol->addWidget(m_sourceDrop);
    quickRow->addWidget(srcWrap, 3);

    auto *mediaWrap = new QWidget(this);
    auto *mediaCol = new QVBoxLayout(mediaWrap);
    mediaCol->setContentsMargins(0, 0, 0, 0);
    mediaCol->setSpacing(4);
    mediaCol->addWidget(new Ink(tr("Media type").toUpper(), 10, QFont::Bold, Ink::Faint, mediaWrap));
    m_mediaDrop = new PaperDropdown(mediaWrap);
    m_mediaDrop->setAccessibleName(tr("Media type"));
    m_mediaDrop->setMinimumHeight(38);
    m_mediaDrop->setItems({{"all", tr("All"), {}}, {"still", tr("Stills"), {}}, {"moving", tr("Moving"), {}}});
    m_mediaDrop->setCurrent("all");
    connect(m_mediaDrop, &PaperDropdown::picked, this, [this](const QString &) { search(false); });
    mediaCol->addWidget(m_mediaDrop);
    quickRow->addWidget(mediaWrap, 2);

    m_sortWrap = new QWidget(this);
    auto *sortCol = new QVBoxLayout(m_sortWrap);
    sortCol->setContentsMargins(0, 0, 0, 0);
    sortCol->setSpacing(4);
    sortCol->addWidget(new Ink(tr("Sort order").toUpper(), 10, QFont::Bold, Ink::Faint, m_sortWrap));
    m_sortDrop = new PaperDropdown(m_sortWrap);
    m_sortDrop->setAccessibleName(tr("Sort order"));
    m_sortDrop->setMinimumHeight(38);
    m_sortDrop->setItems({{"top", tr("Top"), {}}, {"latest", tr("Latest"), {}}, {"random", tr("Random"), {}},
                          {"views", tr("Views"), {}}, {"favourites", tr("Favourites"), {}}});
    m_sortDrop->setCurrent("top");
    connect(m_sortDrop, &PaperDropdown::picked, this, [this](const QString &) { search(false); });
    sortCol->addWidget(m_sortDrop);
    quickRow->addWidget(m_sortWrap, 2);
    col->addLayout(quickRow);

    // 3. Collapsible advanced filters drawer (hidden by default for a clean gallery)
    m_filtersDrawer = new Card(this);
    auto *drawerCol = new QVBoxLayout(m_filtersDrawer);
    drawerCol->setContentsMargins(16, 12, 16, 14);
    drawerCol->setSpacing(10);

    auto *advRow = new QHBoxLayout;
    advRow->setSpacing(10);

    auto *catCol = new QVBoxLayout;
    catCol->setSpacing(4);
    catCol->addWidget(new Ink(tr("Category").toUpper(), 10, QFont::Bold, Ink::Faint, m_filtersDrawer));
    m_catDrop = new PaperDropdown(m_filtersDrawer);
    m_catDrop->setAccessibleName(tr("Category"));
    m_catDrop->setMinimumHeight(38);
    m_catDrop->setItems({{"111", tr("All categories"), {}}, {"100", tr("General"), {}},
                         {"010", tr("Anime"), {}}, {"001", tr("People"), {}}});
    m_catDrop->setCurrent("111");
    connect(m_catDrop, &PaperDropdown::picked, this, [this](const QString &) {
        syncFilterControls();
        search(false);
    });
    catCol->addWidget(m_catDrop);
    advRow->addLayout(catCol, 1);

    auto *resCol = new QVBoxLayout;
    resCol->setSpacing(4);
    resCol->addWidget(new Ink(tr("Minimum resolution").toUpper(), 10, QFont::Bold, Ink::Faint, m_filtersDrawer));
    m_resDrop = new PaperDropdown(m_filtersDrawer);
    m_resDrop->setAccessibleName(tr("Minimum resolution"));
    m_resDrop->setMinimumHeight(38);
    m_resDrop->setItems({{"", tr("Any size"), {}}, {"1920x1080", "1080p+", {}},
                         {"2560x1440", "1440p+", {}}, {"3840x2160", "4K+", {}}});
    m_resDrop->setCurrent("");
    connect(m_resDrop, &PaperDropdown::picked, this, [this](const QString &) {
        syncFilterControls();
        search(false);
    });
    resCol->addWidget(m_resDrop);
    advRow->addLayout(resCol, 1);

    auto *ratioCol = new QVBoxLayout;
    ratioCol->setSpacing(4);
    ratioCol->addWidget(new Ink(tr("Aspect ratio").toUpper(), 10, QFont::Bold, Ink::Faint, m_filtersDrawer));
    m_ratioDrop = new PaperDropdown(m_filtersDrawer);
    m_ratioDrop->setAccessibleName(tr("Aspect ratio"));
    m_ratioDrop->setMinimumHeight(38);
    m_ratioDrop->setItems({{"", tr("Any ratio"), {}}, {"16x9", "16:9", {}}, {"21x9", "21:9", {}},
                           {"16x10", "16:10", {}}, {"portrait", tr("Portrait"), {}}});
    m_ratioDrop->setCurrent("");
    connect(m_ratioDrop, &PaperDropdown::picked, this, [this](const QString &) {
        syncFilterControls();
        search(false);
    });
    ratioCol->addWidget(m_ratioDrop);
    advRow->addLayout(ratioCol, 1);

    drawerCol->addLayout(advRow);

    auto *drawerFoot = new QHBoxLayout;
    drawerFoot->addStretch(1);
    m_resetFiltersBtn = new PaperButton(tr("Reset"), false, m_filtersDrawer);
    connect(m_resetFiltersBtn, &PaperButton::clicked, this, [this] {
        m_catDrop->setCurrent("111");
        m_resDrop->setCurrent("");
        m_ratioDrop->setCurrent("");
        syncFilterControls();
        search(false);
    });
    drawerFoot->addWidget(m_resetFiltersBtn);
    drawerCol->addLayout(drawerFoot);

    m_filtersDrawer->hide();
    col->addWidget(m_filtersDrawer);

    m_status = new Ink(tr("Pick an aggregator or search across all enabled sources."), 12, QFont::Normal, Ink::Soft, this);
    m_status->setWordWrap(true);
    col->addWidget(m_status);

    m_gridHost = new QWidget(this);
    m_grid = new QGridLayout(m_gridHost);
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setSpacing(10);
    col->addWidget(m_gridHost);

    m_moreBtn = new PaperButton(tr("Load more"), false, this);
    m_moreBtn->setVisible(false);
    connect(m_moreBtn, &PaperButton::clicked, this, [this] { search(true); });
    col->addWidget(m_moreBtn, 0, Qt::AlignCenter);

    connect(m_client, &OrigamiClient::sourcesChanged, this, &UnifiedDiscoverView::rebuildSources);
    connect(m_client, &OrigamiClient::discoverFound, this, [this](const OrigamiClient::DiscoverPage &p, bool more) {
        m_busy = false;
        m_page = p.page;
        m_hasMore = p.hasMore;
        m_seed = p.seed;
        if (!more)
            m_items.clear();
        m_items.append(p.items);
        rebuildGrid();
        m_moreBtn->setVisible(m_hasMore);
        QString msg = m_items.isEmpty() ? tr("No wallpapers matched.")
                                        : tr("Showing %1 wallpaper(s).").arg(m_items.size());
        if (!p.warnings.isEmpty())
            msg += QStringLiteral("  ·  ") + p.warnings.join(QStringLiteral("; "));
        m_status->setText(msg);
    });
    connect(m_client, &OrigamiClient::discoverProblem, this, [this](const QString &err) {
        m_busy = false;
        m_status->setText(err);
        emit said(err, true);
    });
    connect(m_client, &OrigamiClient::wallpaperSaved, this, [this] {
        emit said(tr("Saved to your wallpaper library."), false);
    });
    connect(m_client, &OrigamiClient::wallpaperSet, this, [this](const QString &, bool ok, const QString &err) {
        if (!ok)
            emit said(err, true);
        else
            emit said(tr("Applied wallpaper."), false);
    });

    rebuildSources();
    syncFilterControls();
}

void UnifiedDiscoverView::syncFilterControls() {
    const QString src = m_sourceDrop->current();
    const bool showWh = (src.isEmpty() || src == "all" || src == "wallhaven");
    m_sortWrap->setVisible(showWh);
    m_filtersBtn->setVisible(showWh);
    if (!showWh)
        m_filtersDrawer->hide();
    int activeCount = 0;
    if (m_catDrop->current() != "111")
        ++activeCount;
    if (!m_resDrop->current().isEmpty())
        ++activeCount;
    if (!m_ratioDrop->current().isEmpty())
        ++activeCount;
    m_filtersBtn->setText(activeCount > 0 ? tr("Filters (%1)").arg(activeCount) : tr("Filters"));
    m_resetFiltersBtn->setVisible(activeCount > 0);
}

void UnifiedDiscoverView::rebuildSources() {
    QList<PaperDropdown::Item> items;
    items.append({"all", tr("All enabled"), {}});
    for (const auto &s : m_client->wallpaperSources()) {
        if (s.enabled && (s.authKind != "required_key" || s.hasKey)) {
            const QString tag = s.media == "moving" ? tr("Moving") : tr("Stills");
            items.append({s.id, s.name, tag});
        }
    }
    const QString prev = m_sourceDrop->current();
    m_sourceDrop->setItems(items);
    bool kept = false;
    for (const auto &it : items)
        if (it.id == prev)
            kept = true;
    m_sourceDrop->setCurrent(kept ? prev : QStringLiteral("all"));
    syncFilterControls();
    if (!m_loadedOnce && items.size() > 1) {
        m_loadedOnce = true;
        search(false);
    }
}

void UnifiedDiscoverView::search(bool more) {
    if (m_busy)
        return;
    m_busy = true;
    m_status->setText(more ? tr("Loading more wallpapers…") : tr("Searching aggregators…"));
    OrigamiClient::DiscoverQuery q;
    q.source = m_sourceDrop->current();
    q.media = m_mediaDrop->current();
    q.query = m_query->text().trimmed();
    q.sort = m_sortDrop->current();
    q.categories = m_catDrop->current();
    q.atleast = m_resDrop->current();
    q.ratios = m_ratioDrop->current();
    q.page = more ? m_page + 1 : 1;
    q.seed = more ? m_seed : QString();
    m_client->discoverSearch(q, more);
}

void UnifiedDiscoverView::rebuildGrid() {
    while (QLayoutItem *it = m_grid->takeAt(0)) {
        if (it->widget())
            it->widget()->deleteLater();
        delete it;
    }
    const int cols = 3;
    for (int i = 0; i < m_items.size(); ++i) {
        const auto item = m_items[i];
        auto *tile = new DiscoverTile(item, [this, item] { openPreview(item); }, m_gridHost);
        m_grid->addWidget(tile, i / cols, i % cols);
    }
}

void UnifiedDiscoverView::openPreview(const OrigamiClient::DiscoverItem &item) {
    QDialog dlg(this);
    dlg.setWindowTitle(item.title.isEmpty() ? item.sourceName : item.title);
    dlg.resize(620, 460);
    auto *col = new QVBoxLayout(&dlg);
    col->setContentsMargins(18, 16, 18, 16);
    col->setSpacing(12);

    auto *imgLabel = new QLabel(&dlg);
    imgLabel->setAlignment(Qt::AlignCenter);
    imgLabel->setMinimumHeight(280);
    const QImage pic = item.thumb.isEmpty() ? QImage() : Thumbs::get().image(item.thumb);
    if (!pic.isNull()) {
        imgLabel->setPixmap(QPixmap::fromImage(pic).scaled(580, 320, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else if (!item.thumb.isEmpty()) {
        imgLabel->setText(tr("Loading preview…"));
        connect(&Thumbs::get(), &Thumbs::loaded, &dlg, [imgLabel, thumb = item.thumb](const QString &path) {
            if (path != thumb)
                return;
            const QImage loaded = Thumbs::get().image(thumb);
            if (!loaded.isNull())
                imgLabel->setPixmap(QPixmap::fromImage(loaded).scaled(580, 320, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            else
                imgLabel->setText(tr("Preview unavailable"));
        });
    } else {
        imgLabel->setText(tr("Preview unavailable"));
    }
    col->addWidget(imgLabel, 1);

    QString meta = item.sourceName;
    if (item.width > 0 && item.height > 0)
        meta += QStringLiteral("  ·  %1 × %2").arg(item.width).arg(item.height);
    if (item.media == "moving")
        meta += QStringLiteral("  ·  ") + tr("Moving wallpaper");
    auto *metaLbl = new Ink(meta, 13, QFont::DemiBold, Ink::Soft, &dlg);
    col->addWidget(metaLbl);

    auto *btns = new QHBoxLayout;
    btns->setSpacing(8);
    if (!item.page.isEmpty() && item.page.startsWith("https://")) {
        auto *srcBtn = new PaperButton(tr("Open source"), false, &dlg);
        connect(srcBtn, &PaperButton::clicked, &dlg, [url = item.page] { QDesktopServices::openUrl(QUrl(url)); });
        btns->addWidget(srcBtn);
    }
    btns->addStretch();
    auto *saveBtn = new PaperButton(tr("Save to library"), false, &dlg);
    connect(saveBtn, &PaperButton::clicked, &dlg, [&] {
        m_client->discoverSave(item.source, item.id, item.downloadUrl);
        dlg.accept();
    });
    btns->addWidget(saveBtn);

    auto *applyBtn = new PaperButton(tr("Apply"), true, &dlg);
    connect(applyBtn, &PaperButton::clicked, &dlg, [&] {
        m_client->discoverApply(item.source, item.id, item.downloadUrl);
        dlg.accept();
    });
    btns->addWidget(applyBtn);
    col->addLayout(btns);
    dlg.exec();
}
