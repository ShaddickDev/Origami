#include "themecatalog.h"

#include <QHBoxLayout>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QShowEvent>
#include <QVBoxLayout>

#include "displaymanager.h"
#include "home.h"
#include "prismmark.h"
#include "style.h"

CatalogTile::CatalogTile(const OrigamiClient::CatalogTheme &theme, QWidget *parent)
    : WallTile(theme.slug, QString(), parent), m_theme(theme) {
    if (!theme.preview.isEmpty()) {
        m_preview = Thumbs::get().image(theme.preview);
        if (m_preview.isNull()) {
            connect(&Thumbs::get(), &Thumbs::loaded, this, [this](const QString &path) {
                if (path == m_theme.preview) {
                    m_preview = Thumbs::get().image(m_theme.preview);
                    update();
                }
            });
        }
    }
    setAccessibleName(tr("Theme %1 by %2").arg(theme.name, theme.author));
}

void CatalogTile::setLocal(bool light, bool applying) {
    m_mode = light ? tr("Light") : tr("Dark");
    m_applying = applying;
    update();
}

void CatalogTile::setInstalled(bool installed) {
    m_theme.installed = installed;
    update();
}

void CatalogTile::setInUse(bool inUse) {
    m_inUse = inUse;
    update();
}

void CatalogTile::setChosen(bool chosen) {
    m_chosen = chosen;
    update();
}

void CatalogTile::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const qreal lift = m_hover.value() * 3 - m_press.value() * 2;
    const QRectF r = QRectF(rect()).adjusted(4, 4, -4, -6).translated(0, -lift);
    const qreal radius = st.radius();
    st.shadow(p, r, radius, 0.10 + 0.08 * m_hover.value());
    QPainterPath clip;
    clip.addRoundedRect(r, radius, radius);
    p.save();
    p.setClipPath(clip);
    if (!m_preview.isNull()) {
        const QSizeF s = QSizeF(m_preview.size()).scaled(r.size(), Qt::KeepAspectRatioByExpanding);
        p.drawImage(QRectF(r.center() - QPointF(s.width() / 2, s.height() / 2), s), m_preview, m_preview.rect());
    } else {
        // No preview: the theme's own background, a band of its palette,
        // and a sample of its text.
        p.fillRect(r, m_theme.color("background", st.paperHi()));
        const char *semantic[] = {"accent", "red", "green", "yellow", "blue", "magenta"};
        const char *legacy[] = {"accent", "color1", "color2", "color3", "color4", "color5"};
        const qreal bw = r.width() / 6;
        for (int k = 0; k < 6; ++k) {
            const QColor fallback = m_theme.color(legacy[k], m_theme.color("accent", st.accent()));
            p.fillRect(QRectF(r.left() + k * bw, r.bottom() - 26 - r.height() * 0.22, bw + 1, r.height() * 0.22),
                       m_theme.color(semantic[k], fallback));
        }
        p.setPen(m_theme.color("foreground", st.ink()));
        p.setFont(st.font(24, QFont::Bold));
        p.drawText(QRectF(r.left(), r.top(), r.width(), r.height() * 0.5), Qt::AlignCenter, QStringLiteral("Aa"));
    }
    const QRectF strip(r.left(), r.bottom() - 26, r.width(), 26);
    p.fillRect(strip, QColor(0, 0, 0, 130));
    p.setFont(st.font(11, QFont::DemiBold));
    p.setPen(QColor(255, 255, 255, 235));
    // A palette (its slug names its collection) has no stars to show.
    const QString stars =
        !m_mode.isEmpty() ? m_mode : m_theme.slug.contains(':') ? QString() : QStringLiteral("★ %1").arg(QLocale().toString(m_theme.stars));
    const qreal starsW = stars.isEmpty() ? 0 : p.fontMetrics().horizontalAdvance(stars) + 8;
    const QRectF text = strip.adjusted(10, 0, -10, 0);
    p.drawText(text, Qt::AlignVCenter | Qt::AlignTrailing, stars);
    p.drawText(text.adjusted(layoutDirection() == Qt::RightToLeft ? starsW : 0, 0,
                             layoutDirection() == Qt::RightToLeft ? 0 : -starsW, 0),
               Qt::AlignVCenter | Qt::AlignLeading,
               p.fontMetrics().elidedText(m_theme.name, Qt::ElideRight, int(text.width() - starsW)));
    if (m_applying || m_inUse || m_theme.installed || !m_theme.warnings.isEmpty()) {
        const QString badge = m_applying ? tr("Applying…") : m_inUse ? tr("In use") : m_theme.installed ? tr("Installed") : tr("Runs scripts");
        p.setFont(st.font(10, QFont::Bold));
        const qreal w = p.fontMetrics().horizontalAdvance(badge) + 16;
        const QRectF b(layoutDirection() == Qt::RightToLeft ? r.left() + 8 : r.right() - 8 - w, r.top() + 8, w, 20);
        p.setPen(Qt::NoPen);
        p.setBrush(m_inUse ? st.accent() : QColor(0, 0, 0, 150));
        p.drawRoundedRect(b, qMin<qreal>(4, radius), qMin<qreal>(4, radius));
        p.setPen(m_inUse ? st.onAccent() : QColor(255, 255, 255, 235));
        p.drawText(b, Qt::AlignCenter, badge);
    }
    p.restore();
    if (m_chosen || m_inUse) {
        p.setPen(QPen(st.accent(), m_chosen ? 2.5 : 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(1, 1, -1, -1), radius, radius);
    }
    if (keyboardFocus())
        st.focusRing(p, r, radius);
}

ThemeCatalog::ThemeCatalog(OrigamiClient *client, QWidget *parent) : QWidget(parent), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(12);

    auto *urlRow = new QHBoxLayout;
    auto *url = paperField(tr("GitHub repository or omarchytheme.com theme URL"), this);
    auto *installUrl = new PaperButton(tr("Install from URL"), false, this);
    urlRow->addWidget(url, 1);
    urlRow->addWidget(installUrl);
    col->addLayout(urlRow);
    connect(installUrl, &PaperButton::clicked, this, [this, url, installUrl] {
        const auto link = url->text().trimmed();
        if (!m_busy.isEmpty() || link.isEmpty())
            return;
        auto *box = new QMessageBox(QMessageBox::Warning, tr("Install and apply theme?"),
            tr("Themes can run scripts on your computer. Only install from a source you trust.\n\n%1").arg(link),
            QMessageBox::Yes | QMessageBox::Cancel, this);
        box->setTextFormat(Qt::PlainText);
        box->setDefaultButton(QMessageBox::Cancel);
        box->setAttribute(Qt::WA_DeleteOnClose);
        connect(box, &QDialog::finished, this, [this, link, installUrl](int result) {
            if (result != QMessageBox::Yes || !m_busy.isEmpty())
                return;
            m_busy = link;
            installUrl->setEnabled(false);
            installUrl->setText(tr("Installing…"));
            refreshDetail();
            m_client->installCatalogTheme(link, true);
        });
        box->open();
    });
    connect(client, &OrigamiClient::statusChanged, this, [this, installUrl] {
        if (m_client->status() != OrigamiClient::Status::Ready) {
            m_busy.clear();
            installUrl->setEnabled(true);
            installUrl->setText(tr("Install from URL"));
            refreshDetail();
        }
    });

    auto *row = new QHBoxLayout;
    row->setSpacing(12);
    m_field = paperField(tr("Search the catalog"), this);
    row->addWidget(m_field, 1);
    m_sources = new ChipRow(this);
    m_sources->setChips({{"", tr("omarchytheme.com")}, {"tinted", tr("Tinted Theming")}, {"noctalia", tr("Noctalia")}});
    m_sources->setCurrent(QString());
    m_sources->setAccessibleName(tr("Where from"));
    m_sources->hide();
    row->addWidget(m_sources);
    auto *refreshBtn = new PaperButton(tr("Refresh"), false, this);
    connect(refreshBtn, &PaperButton::clicked, this, [this] {
        m_page = 1;
        m_status->setText(tr("Refreshing catalog…"));
        if (m_source.isEmpty())
            m_client->searchCatalog(m_field->text().trimmed(), m_hues->current(), 1, true);
        else
            m_client->searchPalettes(m_source, m_field->text().trimmed(), m_hues->current(), 1);
    });
    row->addWidget(refreshBtn);
    col->addLayout(row);
    connect(m_sources, &ChipRow::picked, this, [this](const QString &id) {
        m_source = id;
        m_sources->setCurrent(id);
        search();
    });
    m_hues = new ChipRow(this);
    m_hues->setChips({{"", tr("Any colour")},
                      {"blue", tr("Blue")},
                      {"green", tr("Green")},
                      {"red", tr("Red")},
                      {"orange", tr("Orange")},
                      {"purple", tr("Purple")},
                      {"yellow", tr("Yellow")},
                      {"pink", tr("Pink")},
                      {"grey", tr("Grey")}});
    m_hues->setCurrent(QString());
    m_hues->setAccessibleName(tr("Colour"));
    col->addWidget(m_hues);
    connect(m_field, &QLineEdit::returnPressed, this, &ThemeCatalog::search);
    connect(m_hues, &ChipRow::picked, this, [this](const QString &id) {
        m_hues->setCurrent(id);
        search();
    });

    m_status = new Ink(QString(), 12, QFont::Normal, Ink::Soft);
    col->addWidget(m_status);

    // What the chosen theme is, and what can be done with it.
    auto *detail = new Card(this);
    m_detail = detail;
    auto *dcol = new QVBoxLayout(detail);
    dcol->setContentsMargins(18, 14, 18, 14);
    dcol->setSpacing(6);
    m_name = new Ink(QString(), 16, QFont::DemiBold);
    m_byline = new Ink(QString(), 12, QFont::Normal, Ink::Soft);
    m_about = new Ink(QString(), 13, QFont::Normal, Ink::Soft);
    m_about->setWordWrap(true);
    m_warnings = new Ink(QString(), 13, QFont::DemiBold);
    m_warnings->setWordWrap(true);
    dcol->addWidget(m_name);
    dcol->addWidget(m_byline);
    dcol->addWidget(m_about);
    dcol->addWidget(m_warnings);
    auto *buttons = new QHBoxLayout;
    buttons->setContentsMargins(0, 6, 0, 0);
    m_install = new PaperButton(QString(), true, detail);
    m_remove = new PaperButton(tr("Remove"), false, detail);
    buttons->addWidget(m_install);
    buttons->addWidget(m_remove);
    buttons->addStretch(1);
    dcol->addLayout(buttons);
    detail->hide();
    col->addWidget(detail);
    connect(m_install, &PaperButton::clicked, this, [this] {
        CatalogTile *t = chosen();
        if (!t || !m_busy.isEmpty())
            return;
        if (t->theme().installed) {
            m_client->setTheme(t->theme().id);
            return;
        }
        m_busy = t->theme().slug;
        // The warnings are on screen beside the button, so pressing it is
        // accepting them.
        m_client->installCatalogTheme(t->theme().slug, !t->theme().warnings.isEmpty());
        refreshDetail();
    });
    connect(m_remove, &PaperButton::clicked, this, [this] {
        CatalogTile *t = chosen();
        if (!t || !m_busy.isEmpty())
            return;
        m_busy = t->theme().slug;
        m_client->removeCatalogTheme(t->theme().slug);
        refreshDetail();
    });

    m_results = new TileGrid(this);
    col->addWidget(m_results);
    auto *moreRow = new QHBoxLayout;
    moreRow->addStretch(1);
    m_more = new PaperButton(tr("More"), false, this);
    moreRow->addWidget(m_more);
    moreRow->addStretch(1);
    col->addLayout(moreRow);
    m_more->hide();
    connect(m_more, &PaperButton::clicked, this, [this] {
        if (m_page >= m_lastPage)
            return;
        m_status->setText(tr("Looking…"));
        ask(m_page + 1);
    });

    connect(client, &OrigamiClient::catalogFound, this, &ThemeCatalog::found);
    connect(client, &OrigamiClient::catalogProblem, this, [this](const QString &error) {
        m_status->setText(tr("The catalog couldn't be read: %1").arg(error));
    });
    connect(client, &OrigamiClient::catalogThemeDone, this,
            [this, installUrl, url](const QString &slug, bool installed, bool ok, const QString &error) {
                if (!installUrl->isEnabled() && slug == m_busy) {
                    installUrl->setEnabled(true);
                    installUrl->setText(tr("Install from URL"));
                    if (ok) {
                        if (slug == url->text().trimmed())
                            url->clear();
                        emit said(tr("Theme installed and applied."), false);
                    }
                }
                m_busy.clear();
                CatalogTile *t = qobject_cast<CatalogTile *>(m_results->tile(slug));
                if (ok && t)
                    t->setInstalled(installed);
                refreshDetail();
                if (!ok)
                    emit said(error, true);
                else if (t)
                    emit said(installed ? tr("Installed %1 and put it on").arg(t->theme().name)
                                        : tr("Removed %1").arg(t->theme().name),
                              false);
            });
    connect(client, &OrigamiClient::themesChanged, this, [this] {
        for (WallTile *w : m_results->tiles())
            if (auto *t = qobject_cast<CatalogTile *>(w))
                t->setInUse(t->theme().installed && t->theme().id == m_client->themes().current);
        refreshDetail();
    });
}

QString ThemeCatalog::status() const { return m_status->text(); }
QString ThemeCatalog::warnings() const { return m_warnings->isVisible() ? m_warnings->text() : QString(); }

void ThemeCatalog::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    // The network is asked only once the page is looked at.
    if (!m_searched)
        search();
}

void ThemeCatalog::search() {
    m_searched = true;
    m_status->setText(tr("Looking…"));
    ask(1);
}

void ThemeCatalog::ask(int page) {
    if (m_source.isEmpty())
        m_client->searchCatalog(m_field->text(), m_hues->current(), page, false);
    else
        m_client->searchPalettes(m_source, m_field->text(), m_hues->current(), page);
}

void ThemeCatalog::setSourcesShown(bool shown) {
    m_sources->setVisible(shown);
    if (!shown && !m_source.isEmpty()) {
        m_source.clear();
        m_sources->setCurrent(QString());
        if (m_searched)
            search();
    }
}

CatalogTile *ThemeCatalog::chosen() const {
    return qobject_cast<CatalogTile *>(m_results->tile(m_chosen));
}

void ThemeCatalog::choose(const QString &slug) {
    m_chosen = slug;
    for (WallTile *w : m_results->tiles())
        if (auto *t = qobject_cast<CatalogTile *>(w))
            t->setChosen(t->id() == slug);
    refreshDetail();
}

void ThemeCatalog::found(const OrigamiClient::CatalogPage &page, bool more) {
    if (!more) {
        m_results->clear();
        m_chosen.clear();
    }
    m_page = page.page;
    m_lastPage = page.lastPage;
    for (const auto &theme : page.themes) {
        auto *tile = new CatalogTile(theme);
        tile->setInUse(theme.installed && theme.id == m_client->themes().current);
        m_results->add(tile);
        connect(tile, &WallTile::picked, this, [this, tile] { choose(tile->id()); });
    }
    if (page.total == 0)
        m_status->setText(tr("No themes match."));
    else if (m_source == "tinted")
        m_status->setText(tr("%n base16 schemes from Tinted Theming, by name. Each becomes an Omarchy theme of yours.", "",
                             int(page.total)));
    else if (m_source == "noctalia")
        m_status->setText(tr("%n palettes from Noctalia's community, by name. Each becomes an Omarchy theme of yours.", "",
                             int(page.total)));
    else
        m_status->setText(tr("%n themes, most stars first.", "", int(page.total)));
    m_more->setVisible(m_page < m_lastPage);
    refreshDetail();
}

void ThemeCatalog::refreshDetail() {
    CatalogTile *t = chosen();
    m_detail->setVisible(t);
    if (!t)
        return;
    const auto &th = t->theme();
    m_name->setText(th.name);
    // A palette has no stars: it's one of a collection.
    if (th.slug.contains(':'))
        m_byline->setText(tr("by %1 · %2").arg(th.author, th.repository));
    else
        m_byline->setText(tr("by %1 · ★ %2 · %3").arg(th.author, QLocale().toString(th.stars), th.repository));
    m_about->setText(th.description);
    m_about->setVisible(!th.description.isEmpty());
    const bool inUse = th.installed && th.id == m_client->themes().current;
    const bool busy = m_busy == th.slug;
    if (!th.warnings.isEmpty() && !th.installed) {
        m_warnings->setText(tr("It does more than set colours: %1. Installing runs nothing by itself, but "
                               "Omarchy will use what it ships.")
                                .arg(th.warnings.join(QStringLiteral("; "))));
        m_warnings->show();
    } else {
        m_warnings->hide();
    }
    m_install->setText(busy             ? tr("Installing…")
                       : inUse          ? tr("In use")
                       : th.installed   ? tr("Put on")
                       : th.warnings.isEmpty() ? tr("Install and put on")
                                               : tr("Install anyway and put on"));
    m_install->setEnabled(!busy && !inUse);
    m_remove->setVisible(th.installed && !inUse);
    m_remove->setEnabled(!busy);
}
