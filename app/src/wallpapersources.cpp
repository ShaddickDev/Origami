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
        QPainterPath clip;
        clip.addRoundedRect(r, 8, 8);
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
        p.drawRoundedRect(r, 8, 8);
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
    col->setSpacing(12);

    // Search + Manage Aggregators bar
    auto *top = new QHBoxLayout;
    top->setSpacing(8);
    m_query = new QLineEdit(this);
    m_query->setPlaceholderText(tr("Search wallpapers across your enabled aggregators…"));
    connect(m_query, &QLineEdit::returnPressed, this, [this] { search(false); });
    top->addWidget(m_query, 1);

    auto *go = new PaperButton(tr("Search"), true, this);
    connect(go, &PaperButton::clicked, this, [this] { search(false); });
    top->addWidget(go);

    auto *manage = new PaperButton(tr("Manage aggregators"), false, this);
    connect(manage, &PaperButton::clicked, this, &UnifiedDiscoverView::openAggregators);
    top->addWidget(manage);
    col->addLayout(top);

    // Source selector chips + Media filter chips
    auto *row1 = new QHBoxLayout;
    row1->setSpacing(10);
    m_sourceChips = new ChipRow(this);
    m_sourceChips->setAccessibleName(tr("Wallpaper aggregator"));
    connect(m_sourceChips, &ChipRow::picked, this, [this](const QString &src) {
        const bool showWh = (src == "all" || src == "wallhaven");
        m_whFilters->setVisible(showWh);
        search(false);
    });
    row1->addWidget(m_sourceChips, 1);

    m_mediaChips = new ChipRow(this);
    m_mediaChips->setAccessibleName(tr("Media type"));
    m_mediaChips->setChips({{"all", tr("All")}, {"still", tr("Stills")}, {"moving", tr("Moving")}});
    m_mediaChips->setCurrent("all");
    connect(m_mediaChips, &ChipRow::picked, this, [this](const QString &) { search(false); });
    row1->addWidget(m_mediaChips);
    col->addLayout(row1);

    // Sort + Wallhaven capability filters
    m_whFilters = new QWidget(this);
    auto *fCol = new QVBoxLayout(m_whFilters);
    fCol->setContentsMargins(0, 0, 0, 0);
    fCol->setSpacing(6);

    auto *sortRow = new QHBoxLayout;
    sortRow->setSpacing(8);
    m_sortChips = new ChipRow(m_whFilters);
    m_sortChips->setAccessibleName(tr("Sort order"));
    m_sortChips->setChips({{"top", tr("Top")}, {"latest", tr("Latest")}, {"random", tr("Random")},
                           {"views", tr("Views")}, {"favourites", tr("Favourites")}});
    m_sortChips->setCurrent("top");
    connect(m_sortChips, &ChipRow::picked, this, [this](const QString &) { search(false); });
    sortRow->addWidget(m_sortChips);

    m_catChips = new ChipRow(m_whFilters);
    m_catChips->setAccessibleName(tr("Category"));
    m_catChips->setChips({{"111", tr("All categories")}, {"100", tr("General")}, {"010", tr("Anime")}, {"001", tr("People")}});
    m_catChips->setCurrent("111");
    connect(m_catChips, &ChipRow::picked, this, [this](const QString &) { search(false); });
    sortRow->addWidget(m_catChips);
    sortRow->addStretch();
    fCol->addLayout(sortRow);

    auto *dimRow = new QHBoxLayout;
    dimRow->setSpacing(8);
    m_resChips = new ChipRow(m_whFilters);
    m_resChips->setAccessibleName(tr("Minimum resolution"));
    m_resChips->setChips({{"", tr("Any size")}, {"1920x1080", "1080p+"}, {"2560x1440", "1440p+"}, {"3840x2160", "4K+"}});
    m_resChips->setCurrent("");
    connect(m_resChips, &ChipRow::picked, this, [this](const QString &) { search(false); });
    dimRow->addWidget(m_resChips);

    m_ratioChips = new ChipRow(m_whFilters);
    m_ratioChips->setAccessibleName(tr("Aspect ratio"));
    m_ratioChips->setChips({{"", tr("Any ratio")}, {"16x9", "16:9"}, {"21x9", "21:9"}, {"16x10", "16:10"}, {"portrait", tr("Portrait")}});
    m_ratioChips->setCurrent("");
    connect(m_ratioChips, &ChipRow::picked, this, [this](const QString &) { search(false); });
    dimRow->addWidget(m_ratioChips);
    dimRow->addStretch();
    fCol->addLayout(dimRow);
    col->addWidget(m_whFilters);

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

    connect(m_client, &OrigamiClient::sourcesChanged, this, &UnifiedDiscoverView::rebuildSourceChips);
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

    rebuildSourceChips();
}

void UnifiedDiscoverView::rebuildSourceChips() {
    QList<ChipRow::Chip> chips;
    chips.append({"all", tr("All enabled")});
    for (const auto &s : m_client->wallpaperSources()) {
        if (s.enabled && (s.authKind != "required_key" || s.hasKey))
            chips.append({s.id, s.name});
    }
    const QString prev = m_sourceChips->current();
    m_sourceChips->setChips(chips);
    bool kept = false;
    for (const auto &c : chips)
        if (c.id == prev)
            kept = true;
    m_sourceChips->setCurrent(kept ? prev : QStringLiteral("all"));
    if (!m_loadedOnce && chips.size() > 1) {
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
    q.source = m_sourceChips->current();
    q.media = m_mediaChips->current();
    q.query = m_query->text().trimmed();
    q.sort = m_sortChips->current();
    q.categories = m_catChips->current();
    q.atleast = m_resChips->current();
    q.ratios = m_ratioChips->current();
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
    if (!pic.isNull())
        imgLabel->setPixmap(QPixmap::fromImage(pic).scaled(580, 320, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    else
        imgLabel->setText(tr("Preview unavailable"));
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
