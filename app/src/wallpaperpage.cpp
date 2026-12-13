#include "wallpaperpage.h"

#include <QFileInfo>
#include <QDialog>
#include <QDesktopServices>
#include <QUrl>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QVBoxLayout>

#include "chrome.h"
#include "displaymanager.h"
#include "home.h"
#include "prismmark.h"
#include "style.h"

static constexpr int kGap = 14;

WallpaperColors::WallpaperColors(OrigamiClient *client, QWidget *parent) : Card(parent), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(24, 18, 24, 20);
    col->setSpacing(8);
    auto *top = new QHBoxLayout;
    top->addWidget(new Ink(tr("Colours from the wallpaper"), 15, QFont::DemiBold));
    top->addStretch(1);
    m_modes = new ChipRow(this);
    m_modes->setChips({{"off", tr("Off")}, {"origami", tr("Origami only")}, {"everything", tr("Everything")}});
    m_modes->setAccessibleName(tr("Colours from the wallpaper"));
    top->addWidget(m_modes);
    col->addLayout(top);
    m_about = new Ink(QString(), 12, QFont::Normal, Ink::Soft);
    m_about->setWordWrap(true);
    col->addWidget(m_about);
    // Room for the palette's dots, drawn in paintEvent.
    m_swatchRow = new QWidget(this);
    m_swatchRow->setFixedHeight(22);
    col->addWidget(m_swatchRow);

    m_removeMatugen = new PaperButton(tr("Remove Matugen (installed by Origami)"), false, this);
    m_removeMatugen->setVisible(client->matugenRemovable());
    col->addWidget(m_removeMatugen, 0, Qt::AlignLeft);
    connect(m_removeMatugen, &PaperButton::clicked, this, [this] {
        ask(tr("Matugen was installed automatically by Origami for theme creation and wallpaper colours. Remove it safely now?"),
            tr("Remove Matugen"), [this] {
                m_removeMatugen->setEnabled(false);
                m_client->removeMatugen();
            });
    });
    connect(client, &OrigamiClient::matugenRemovableChanged, this, [this] {
        m_removeMatugen->setVisible(m_client->matugenRemovable());
        m_removeMatugen->setEnabled(true);
    });
    connect(client, &OrigamiClient::matugenRemoved, this, [this](bool ok, const QString &err) {
        m_removeMatugen->setEnabled(true);
        if (ok)
            emit said(tr("Removed Matugen safely."), false);
        else if (!err.isEmpty())
            emit said(err, true);
    });

    m_ask = new QWidget(this);
    auto *askCol = new QVBoxLayout(m_ask);
    askCol->setContentsMargins(0, 6, 0, 0);
    m_question = new Ink(QString(), 13, QFont::DemiBold);
    m_question->setWordWrap(true);
    askCol->addWidget(m_question);
    auto *row = new QHBoxLayout;
    row->addStretch(1);
    m_no = new PaperButton(tr("Not now"), false, m_ask);
    m_yes = new PaperButton(QString(), true, m_ask);
    row->addWidget(m_no);
    row->addWidget(m_yes);
    askCol->addLayout(row);
    m_ask->hide();
    col->addWidget(m_ask);
    connect(m_no, &PaperButton::clicked, this, [this] {
        m_ask->hide();
        m_onYes = {};
        refresh();
    });
    connect(m_yes, &PaperButton::clicked, this, [this] {
        m_ask->hide();
        if (auto f = std::exchange(m_onYes, {}))
            f();
        refresh();
    });

    connect(m_modes, &ChipRow::picked, this, &WallpaperColors::pick);
    connect(client, &OrigamiClient::colorsChanged, this, &WallpaperColors::refresh);
    connect(client, &OrigamiClient::packagesDone, this, [this](bool ok) {
        if (!m_waiting)
            return;
        m_waiting = false;
        if (ok) {
            m_requestedMode = m_wanted;
            m_client->setColorsMode(m_wanted, {"matugen"});
        } else {
            emit said(tr("Matugen wasn't installed, so wallpaper colours stay as they were."), true);
        }
        refresh();
    });
    connect(client, &OrigamiClient::colorsDone, this, [this](bool ok, const QString &error) {
        const QString requested = std::exchange(m_requestedMode, {});
        if (!ok) {
            emit said(error, true);
            return;
        }
        if (requested != "off" && m_client->colorsMode() != "off")
            return;
        // Off: Matugen may go too, if Origami installed it and nothing needs it.
        QPointer<WallpaperColors> self(this);
        m_client->colorsLeftovers([self](const QStringList &left) {
            if (self && !left.isEmpty())
                self->ask(tr("Matugen was installed for wallpaper colours and nothing else needs it. Remove it too? Your package manager "
                             "asks for your password in a terminal."),
                          tr("Remove Matugen"), [self, left] {
                              if (self)
                                  self->m_client->changePackages(left, false);
                          });
        });
    });
    refresh();
}

QString WallpaperColors::asking() const { return m_ask->isHidden() ? QString() : m_question->text(); }

void WallpaperColors::ask(const QString &question, const QString &yes, std::function<void()> onYes) {
    m_question->setText(question);
    m_yes->setText(yes);
    m_onYes = std::move(onYes);
    m_ask->show();
    refresh();
}

void WallpaperColors::pick(const QString &mode) {
    if (mode == m_client->colorsMode() || m_client->colorsBusy())
        return;
    if (mode != "off" && !m_client->hasMatugen()) {
        m_wanted = mode;
        ask(tr("Wallpaper colours need Matugen, which makes a palette from a picture. Install it? Your package manager asks for "
               "your password in a terminal."),
            tr("Install Matugen"), [this] {
                m_waiting = true;
                m_client->changePackages({"matugen"}, true);
            });
        return;
    }
    m_requestedMode = mode;
    m_client->setColorsMode(mode, {});
}

void WallpaperColors::refresh() {
    const QString mode = m_client->colorsMode();
    m_modes->setCurrent(mode);
    m_modes->setEnabled(!m_client->colorsBusy() && !m_waiting && m_ask->isHidden());
    if (m_client->colorsBusy())
        m_about->setText(tr("Making the palette…"));
    else if (m_waiting)
        m_about->setText(tr("Installing Matugen in the terminal…"));
    else if (mode == "origami")
        m_about->setText(tr("Origami's app, bar and Spotlight take their colours from the wallpaper, and follow it "
                            "when it changes. The rest of the desktop keeps the theme's."));
    else if (mode == "everything")
        m_about->setText(tr("The whole desktop wears a theme made from the wallpaper, and follows it when it "
                            "changes. Picking another theme turns this off; so does Off, back to the theme you had."));
    else
        m_about->setText(tr("Colours come from the theme. Matugen can make a palette from the wallpaper instead."));
    m_swatches.clear();
    const auto palette = m_client->colorsPalette();
    for (const char *key : {"background", "foreground", "accent", "selection", "red", "yellow", "green", "cyan",
                               "blue", "magenta"})
        if (palette.contains(key))
            m_swatches << palette.value(key);
    m_swatchRow->setVisible(!m_swatches.isEmpty());
    update();
}

void WallpaperColors::paintEvent(QPaintEvent *event) {
    Card::paintEvent(event);
    if (m_swatches.isEmpty() || !m_swatchRow->isVisible())
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect r = m_swatchRow->geometry();
    const bool rtl = layoutDirection() == Qt::RightToLeft;
    for (int i = 0; i < m_swatches.size(); ++i) {
        const qreal x = rtl ? r.right() - 9 - i * 24 : r.left() + 9 + i * 24;
        p.setPen(QPen(Style::get().line(), 1));
        p.setBrush(QColor(m_swatches[i]));
        p.drawEllipse(QPointF(x, r.center().y()), 9, 9);
    }
}

WallTile::WallTile(const QString &id, const QString &thumb, QWidget *parent)
    : Tactile(parent), m_id(id), m_thumbPath(thumb) {
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    if (!m_thumbPath.isEmpty()) {
        m_thumb = Thumbs::get().image(m_thumbPath);
        if (m_thumb.isNull()) {
            connect(&Thumbs::get(), &Thumbs::loaded, this, [this](const QString &path) {
                if (path == m_thumbPath) {
                    m_thumb = Thumbs::get().image(m_thumbPath);
                    update();
                }
            });
        }
    }
    setAccessibleName(tr("Wallpaper %1").arg(id));
}

void WallTile::setCaption(const QString &caption) {
    m_caption = caption;
    update();
}

void WallTile::setCurrent(bool current) {
    m_current = current;
    update();
}

void WallTile::setSaved(bool saved) {
    m_saved = saved;
    update();
}

void WallTile::setBusy(bool busy) {
    m_busy = busy;
    update();
}

void WallTile::setSelectedIndex(int index) {
    if (m_selectedIndex == index)
        return;
    m_selectedIndex = index;
    update();
}

void WallTile::paintEvent(QPaintEvent *) {
    const Style &st = Style::get();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const qreal lift = m_hover.value() * 3 - m_press.value() * 2;
    QRectF r = QRectF(rect()).adjusted(4, 4, -4, -6).translated(0, -lift);
    const qreal radius = st.radius();
    st.shadow(p, r, radius, 0.10 + 0.08 * m_hover.value());
    QPainterPath clip;
    clip.addRoundedRect(r, radius, radius);
    p.save();
    p.setClipPath(clip);
    if (m_thumb.isNull()) {
        p.fillRect(r, st.paperHi());
    } else {
        // Fills the tile, cropped from the middle.
        const QSizeF s = QSizeF(m_thumb.size()).scaled(r.size(), Qt::KeepAspectRatioByExpanding);
        p.drawImage(QRectF(r.center() - QPointF(s.width() / 2, s.height() / 2), s), m_thumb, m_thumb.rect());
    }
    // A strip along the bottom for the caption.
    const QRectF strip(r.left(), r.bottom() - 26, r.width(), 26);
    p.fillRect(strip, QColor(0, 0, 0, 120));
    p.setFont(st.font(11, QFont::DemiBold));
    p.setPen(QColor(255, 255, 255, 230));
    QString caption = m_caption;
    if (m_busy)
        caption = tr("Downloading…");
    p.drawText(strip.adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeading, p.fontMetrics().elidedText(caption, Qt::ElideRight, int(strip.width()) - 20));
    if (m_current || m_saved) {
        const QString badge = m_current ? tr("Background") : tr("Downloaded");
        p.setFont(st.font(10, QFont::Bold));
        const qreal w = p.fontMetrics().horizontalAdvance(badge) + 16;
        const QRectF b(layoutDirection() == Qt::RightToLeft ? r.left() + 8 : r.right() - 8 - w, r.top() + 8, w, 20);
        p.setPen(Qt::NoPen);
        p.setBrush(m_current ? st.accent() : QColor(0, 0, 0, 140));
        p.drawRoundedRect(b, qMin<qreal>(4, radius), qMin<qreal>(4, radius));
        p.setPen(m_current ? st.onAccent() : QColor(255, 255, 255, 230));
        p.drawText(b, Qt::AlignCenter, badge);
    }
    p.restore();
    if (m_selectedIndex > 0) {
        p.setPen(QPen(st.accent(), 3.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(1.5, 1.5, -1.5, -1.5), radius, radius);
        const QRectF circle(r.left() + 8, r.top() + 8, 22, 22);
        p.setPen(Qt::NoPen);
        p.setBrush(st.accent());
        p.drawEllipse(circle);
        p.setFont(st.font(11, QFont::Bold));
        p.setPen(st.onAccent());
        p.drawText(circle, Qt::AlignCenter, QString::number(m_selectedIndex));
    } else if (m_current) {
        p.setPen(QPen(st.accent(), 2.5));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(1, 1, -1, -1), radius, radius);
    }
    if (keyboardFocus())
        st.focusRing(p, r, radius);
}

void WallTile::mouseReleaseEvent(QMouseEvent *event) {
    Tactile::mouseReleaseEvent(event);
    if (rect().contains(event->position().toPoint()) && event->button() == Qt::LeftButton) {
        if (event->modifiers() & Qt::ControlModifier)
            emit toggleSelected();
        else
            emit picked();
    }
}

void WallTile::keyPressEvent(QKeyEvent *event) {
    const bool rtl = layoutDirection() == Qt::RightToLeft;
    switch (event->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        emit picked();
        return;
    case Qt::Key_Delete:
        emit forget();
        return;
    case Qt::Key_Left:
        emit step(rtl ? 1 : -1, 0);
        return;
    case Qt::Key_Right:
        emit step(rtl ? -1 : 1, 0);
        return;
    case Qt::Key_Up:
        emit step(0, -1);
        return;
    case Qt::Key_Down:
        emit step(0, 1);
        return;
    default:
        Tactile::keyPressEvent(event);
    }
}

TileGrid::TileGrid(QWidget *parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
}

void TileGrid::clear() {
    for (auto *tile : m_tiles) { tile->hide(); tile->deleteLater(); }
    m_tiles.clear();
    updateGeometry();
}

void TileGrid::add(WallTile *tile) {
    tile->setParent(this);
    m_tiles << tile;
    connect(tile, &WallTile::step, this, [this, tile](int dx, int dy) {
        const int i = int(m_tiles.indexOf(tile)) + dx + dy * columns(width());
        if (i >= 0 && i < m_tiles.size())
            m_tiles[i]->setFocus(Qt::TabFocusReason);
    });
    tile->show();
    place();
    updateGeometry();
}

WallTile *TileGrid::tile(const QString &id) const {
    for (WallTile *t : m_tiles)
        if (t->id() == id)
            return t;
    return nullptr;
}

int TileGrid::columns(int width) const { return qMax(1, (width + kGap) / (200 + kGap)); }

int TileGrid::heightForWidth(int width) const {
    if (m_tiles.isEmpty())
        return 0;
    const int cols = columns(width);
    const int w = (width - (cols - 1) * kGap) / cols;
    const int h = w * 10 / 16 + 6;
    const int rows = int((m_tiles.size() + cols - 1) / cols);
    return rows * h + (rows - 1) * kGap;
}

QSize TileGrid::sizeHint() const { return {720, heightForWidth(720)}; }

void TileGrid::resizeEvent(QResizeEvent *) { place(); }

void TileGrid::place() {
    const int cols = columns(width());
    const int w = (width() - (cols - 1) * kGap) / cols;
    const int h = w * 10 / 16 + 6;
    const bool rtl = layoutDirection() == Qt::RightToLeft;
    for (int i = 0; i < m_tiles.size(); ++i) {
        const int col = i % cols, row = i / cols;
        const int x = col * (w + kGap);
        m_tiles[i]->setGeometry(rtl ? width() - x - w : x, row * (h + kGap), w, h);
    }
}

// A text field drawn as a strip of paper.
QLineEdit *paperField(const QString &placeholder, QWidget *parent) {
    auto *f = new QLineEdit(parent);
    f->setPlaceholderText(placeholder);
    f->setAccessibleName(placeholder);
    f->setAttribute(Qt::WA_MacShowFocusRect, false);
    const auto restyle = [f] {
        const Style &st = Style::get();
        f->setFont(st.font(14));
        f->setStyleSheet(QStringLiteral("QLineEdit { background: %1; color: %2; border: 1px solid %3; border-radius: %4px;"
                                        " padding: 8px 12px; selection-background-color: %5; }"
                                        "QLineEdit:focus { border-color: %5; }")
                             .arg(st.paper().name(), st.ink().name(), st.line().name())
                             .arg(int(qMin<qreal>(6, st.radius())))
                             .arg(st.accent().name()));
        QPalette pal = f->palette();
        pal.setColor(QPalette::PlaceholderText, st.inkFaint());
        f->setPalette(pal);
    };
    restyle();
    QObject::connect(&Style::get(), &Style::changed, f, restyle);
    return f;
}

static QString sizeCaption(int w, int h) {
    // Isolated left to right, so 3840 × 2160 doesn't turn around in Arabic.
    return w > 0 ? QStringLiteral("\u2066%1 × %2\u2069").arg(w).arg(h) : QString();
}

WallpaperBrowser::WallpaperBrowser(OrigamiClient *client, QWidget *parent) : QWidget(parent), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    connect(client, &OrigamiClient::wallpaperSaved, this, [this] { emit said(tr("Saved to library"), false); });

    auto *row = new QHBoxLayout;
    row->setSpacing(12);
    m_field = paperField(tr("Search Wallhaven"), this);
    row->addWidget(m_field, 1);
    m_sorts = new ChipRow(this);
    m_sorts->setChips({{"top", tr("Top")}, {"latest", tr("Latest")}, {"random", tr("Random")}});
    m_sorts->setCurrent("top");
    m_sorts->setAccessibleName(tr("Order"));
    row->addWidget(m_sorts);
    col->addLayout(row);
    connect(m_field, &QLineEdit::returnPressed, this, &WallpaperBrowser::search);
    connect(m_sorts, &ChipRow::picked, this, [this](const QString &id) {
        m_sorts->setCurrent(id);
        search();
    });

    auto *statusRow = new QHBoxLayout;
    m_status = new Ink(QString(), 12, QFont::Normal, Ink::Soft);
    statusRow->addWidget(m_status, 1);
    m_themeFromCollection = new PaperButton(QString(), false, this);
    statusRow->addWidget(m_themeFromCollection);
    col->addLayout(statusRow);
    connect(m_themeFromCollection, &PaperButton::clicked, this, [this] {
        m_client->makeTheme(QStringLiteral("collection:%1:%2").arg(m_collection).arg(m_collectionLabel), true);
        refreshMaking();
    });
    m_results = new TileGrid(this);
    col->addWidget(m_results);
    auto *moreRow = new QHBoxLayout;
    moreRow->addStretch(1);
    m_more = new PaperButton(tr("More"), false, this);
    moreRow->addWidget(m_more);
    moreRow->addStretch(1);
    col->addLayout(moreRow);
    connect(m_more, &PaperButton::clicked, this, [this] {
        if (m_page >= m_lastPage)
            return;
        m_status->setText(tr("Looking…"));
        if (m_collection > 0)
            m_client->openCollection(m_collection, m_page + 1);
        else
            m_client->searchWallpapers(m_field->text(), m_sorts->current(), m_page + 1, m_seed);
    });

    // The user's own Wallhaven, with a key.
    auto *account = new Card(this);
    auto *acol = new QVBoxLayout(account);
    acol->setContentsMargins(24, 18, 24, 20);
    acol->setSpacing(8);
    acol->addWidget(new Ink(tr("Your Wallhaven collections"), 15, QFont::DemiBold));
    m_accountNote = new Ink(QString(), 12, QFont::Normal, Ink::Soft);
    m_accountNote->setWordWrap(true);
    acol->addWidget(m_accountNote);
    auto *fields = new QHBoxLayout;
    fields->setSpacing(10);
    m_user = paperField(tr("Username"), account);
    m_key = paperField(tr("API key"), account);
    m_key->setEchoMode(QLineEdit::Password);
    fields->addWidget(m_user, 1);
    fields->addWidget(m_key, 2);
    m_saveAccount = new PaperButton(tr("Save"), true, account);
    m_forgetAccount = new PaperButton(tr("Forget"), false, account);
    fields->addWidget(m_saveAccount);
    fields->addWidget(m_forgetAccount);
    acol->addLayout(fields);
    m_collectionChips = new ChipRow(account);
    m_collectionChips->setAccessibleName(tr("Collections"));
    acol->addWidget(m_collectionChips);
    auto *toggle = new PaperButton(tr("Wallhaven account & collections"));
    col->insertWidget(0, toggle, 0, Qt::AlignLeft);
    col->insertWidget(1, account);
    account->setVisible(client->wallhavenKey());
    connect(toggle, &PaperButton::clicked, account, [account] { account->setVisible(account->isHidden()); });
    connect(client, &OrigamiClient::wallhavenAccountChanged, account, [account, client] {
        if (client->wallhavenKey()) account->show();
    });
    connect(m_saveAccount, &PaperButton::clicked, this, [this] {
        m_client->setWallhavenAccount(m_user->text().trimmed(), m_key->text().trimmed());
        m_key->clear();
    });
    connect(m_key, &QLineEdit::returnPressed, m_saveAccount, &PaperButton::clicked);
    connect(m_forgetAccount, &PaperButton::clicked, this, [this] {
        m_client->setWallhavenAccount({}, {});
        m_user->clear();
        m_key->clear();
    });
    connect(m_collectionChips, &ChipRow::picked, this, [this](const QString &id) {
        m_collectionChips->setCurrent(id);
        m_collection = id.toLongLong();
        for (const auto &c : m_client->collections())
            if (c.id == m_collection)
                m_collectionLabel = c.label;
        refreshMaking();
        m_status->setText(tr("Looking…"));
        m_client->openCollection(m_collection, 1);
    });

    connect(client, &OrigamiClient::wallpapersFound, this, &WallpaperBrowser::found);
    connect(client, &OrigamiClient::wallpaperProblem, this, [this](const QString &error) {
        m_status->setText(error);
        emit said(error, true);
    });
    connect(client, &OrigamiClient::savedWallpapersChanged, this, &WallpaperBrowser::markResults);
    connect(client, &OrigamiClient::wallhavenAccountChanged, this, &WallpaperBrowser::refreshAccount);
    connect(client, &OrigamiClient::collectionsChanged, this, &WallpaperBrowser::refreshAccount);
    connect(client, &OrigamiClient::wallpaperSet, this, [this](const QString &, bool ok, const QString &error) {
        if (ok)
            emit said(tr("New background"), false);
        else
            emit said(error, true);
    });
    connect(client, &OrigamiClient::themeMade, this, [this](const QString &id, bool ok, const QString &error) {
        refreshMaking();
        if (ok)
            emit said(tr("Made the theme %1 and put it on").arg(id), false);
        else
            emit said(error, true);
    });
    connect(client, &OrigamiClient::savedWallpapersChanged, this, &WallpaperBrowser::refreshMaking);
    markResults();
    refreshAccount();
    refreshMaking();
    m_more->hide();
}

QString WallpaperBrowser::status() const { return m_status->text(); }

void WallpaperBrowser::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    // The network is reached only once the page is looked at.
    if (!m_searched)
        search();
}

void WallpaperBrowser::refreshMaking() {
    const bool busy = m_client->makingTheme();
    m_themeFromCollection->setVisible(m_collection > 0);
    m_themeFromCollection->setText(busy ? tr("Making the theme…") : tr("Make a theme from %1").arg(m_collectionLabel));
    m_themeFromCollection->setEnabled(!busy);
}

void WallpaperBrowser::search() {
    m_searched = true;
    m_collection = 0;
    if (m_themeFromCollection)
        refreshMaking();
    m_collectionChips->setCurrent({});
    m_seed.clear();
    m_status->setText(tr("Looking…"));
    m_client->searchWallpapers(m_field->text().trimmed(), m_sorts->current(), 1, {});
}

void WallpaperBrowser::found(const OrigamiClient::WallpaperPage &page, bool more) {
    if (!more)
        m_results->clear();
    m_page = page.page;
    m_lastPage = page.lastPage;
    m_seed = page.seed;
    for (const auto &w : page.wallpapers) {
        auto *t = new WallTile(w.id, w.thumb);
        t->setCaption(sizeCaption(w.width, w.height));
        connect(t, &WallTile::picked, this, [this, w] {
            auto *dialog = new QDialog(this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->setObjectName("discoverPreview");
            dialog->setWindowTitle(tr("Wallhaven preview"));
            auto *layout = new QVBoxLayout(dialog);
            auto *image = new QLabel;
            image->setAlignment(Qt::AlignCenter);
            const QPixmap pix(w.thumb);
            if (!pix.isNull())
                image->setPixmap(pix.scaled(640, 350, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            else image->setText(tr("Preview unavailable"));
            layout->addWidget(image);
            layout->addWidget(new Ink(sizeCaption(w.width, w.height), 13, QFont::Normal, Ink::Soft));
            auto *buttons = new QHBoxLayout;
            auto *source = new PaperButton(tr("Source"));
            buttons->addWidget(source);
            connect(source, &PaperButton::clicked, dialog, [w] { QDesktopServices::openUrl(QUrl(w.page)); });
            buttons->addStretch();
            bool saved = false, current = false;
            for (const auto &entry : m_client->savedWallpapers())
                if (entry.id == w.id) { saved = true; current = entry.current; }
            auto *save = new PaperButton(saved ? tr("In library") : tr("Save to library"));
            save->setObjectName("saveWallpaper");
            save->setEnabled(!saved && m_client->settingWallpaper().isEmpty());
            buttons->addWidget(save);
            connect(save, &PaperButton::clicked, dialog, [this, dialog, w] {
                dialog->accept();
                m_client->saveWallpaper(w.id);
            });
            auto *apply = new PaperButton(current ? tr("Current background") : tr("Apply"), true);
            apply->setObjectName("applyWallpaper");
            apply->setEnabled(!current && m_client->settingWallpaper().isEmpty());
            buttons->addWidget(apply);
            connect(apply, &PaperButton::clicked, dialog, [this, dialog, w] {
                dialog->accept();
                m_client->setWallpaper(w.id);
            });
            layout->addLayout(buttons);
            dialog->open();
        });
        m_results->add(t);
    }
    markResults();
    const int shown = int(m_results->tiles().size());
    m_status->setText(shown == 0 ? tr("Nothing found. Try other words.")
                                 : tr("%n pictures, safe for work, from Wallhaven", "", int(page.total)));
    m_more->setVisible(m_page < m_lastPage && shown > 0);
}

void WallpaperBrowser::markResults() {
    for (WallTile *t : m_results->tiles()) {
        bool saved = false, current = false;
        for (const auto &s : m_client->savedWallpapers())
            if (s.id == t->id()) {
                saved = true;
                current = s.current;
            }
        t->setSaved(saved);
        t->setCurrent(current);
        t->setBusy(m_client->settingWallpaper() == t->id());
    }
}

void WallpaperBrowser::refreshAccount() {
    const bool key = m_client->wallhavenKey();
    if (!m_user->hasFocus())
        m_user->setText(m_client->wallhavenUser());
    m_key->setPlaceholderText(key ? tr("API key saved") : tr("API key"));
    m_forgetAccount->setVisible(key || !m_client->wallhavenUser().isEmpty());
    m_accountNote->setText(key ? tr("Pick a collection to see it. Still only safe-for-work pictures.")
                               : tr("Optional. Your username and the API key from Wallhaven's account settings open "
                                    "your collections. The key is kept for you alone and never shown again."));
    QList<ChipRow::Chip> chips;
    for (const auto &c : m_client->collections())
        chips << ChipRow::Chip{QString::number(c.id), QStringLiteral("%1 · %2").arg(c.label).arg(c.count)};
    m_collectionChips->setChips(chips);
    m_collectionChips->setVisible(!chips.isEmpty());
}
