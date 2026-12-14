#include "appspage.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QShowEvent>
#include <QVBoxLayout>
#include <functional>

#include "chrome.h"
#include "displaymanager.h"
#include "motion.h"
#include "prismmark.h"
#include "style.h"
#include "wallpaperpage.h"

namespace {

using ManagedApp = OrigamiClient::ManagedApp;

QString kindBadgeText(const ManagedApp &app) {
    if (app.kind == "webapp")
        return AppsPage::tr("Webapp");
    if (app.kind == "flatpak")
        return AppsPage::tr("Flatpak");
    if (app.id.startsWith("local:"))
        return AppsPage::tr("Local");
    return AppsPage::tr("App");
}

QIcon resolveAppIcon(const QString &icon) {
    if (icon.isEmpty())
        return {};
    if (icon.startsWith('/') || QFileInfo::exists(icon)) {
        QIcon fileIcon(icon);
        if (!fileIcon.isNull())
            return fileIcon;
    }
    return QIcon::fromTheme(icon);
}

// One row in the Apps & Webapps list: click anywhere to select for bulk
// removal, or click the quick Remove pill on the right to stage just this item.
class AppRow : public Tactile {
public:
    AppRow(const ManagedApp &app, bool selected, bool busy, QWidget *parent = nullptr)
        : Tactile(parent),
          m_app(app),
          m_icon(resolveAppIcon(app.icon)),
          m_selected(selected),
          m_busy(busy) {
        setMouseTracking(true);
        setFixedHeight(60);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setCursor(app.isProtected || busy ? Qt::ArrowCursor : Qt::PointingHandCursor);
        setFocusPolicy(app.isProtected ? Qt::NoFocus : Qt::StrongFocus);
        setAccessibleName(app.name);
    }

    std::function<void()> onToggle;
    std::function<void()> onQuickRemove;

protected:
    QRectF quickRemoveRect() const {
        const qreal w = 78, h = 28;
        return QRectF(width() - w - 14, (height() - h) / 2.0, w, h);
    }

    void paintEvent(QPaintEvent *) override {
        const Style &st = Style::get();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);

        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        const qreal rad = st.smallRadius();
        const qreal hover = m_app.isProtected ? 0.0 : m_hover.value();

        const QColor fill = m_selected
            ? Style::mix(st.paper(), st.accent(), st.light() ? 0.14 : 0.18)
            : Style::mix(st.paper(), st.paperHi(), 0.25 + 0.75 * hover);
        const QColor border = m_selected
            ? st.accent()
            : hover > 0.1 ? Style::mix(st.line(), st.accent(), 0.45 * hover) : st.line();

        p.setPen(QPen(border, m_selected ? 1.5 : 1.0));
        p.setBrush(fill);
        p.drawRoundedRect(r, rad, rad);

        // Checkbox / protected indicator on the left.
        const QRectF box(16, (height() - 20) / 2.0, 20, 20);
        if (m_app.isProtected) {
            p.setPen(QPen(st.line(), 1.2));
            p.setBrush(Style::alpha(st.inkFaint(), 0.12));
            p.drawRoundedRect(box, 5, 5);
            p.setPen(QPen(st.inkFaint(), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawRoundedRect(QRectF(box.left() + 5, box.top() + 9, 10, 7), 1.5, 1.5);
            p.drawArc(QRectF(box.left() + 6.5, box.top() + 4.5, 7, 9), 0, 180 * 16);
        } else {
            p.setPen(QPen(m_selected ? st.accent() : Style::mix(st.line(), st.inkSoft(), 0.5), 1.5));
            p.setBrush(m_selected ? st.accent() : Qt::NoBrush);
            p.drawRoundedRect(box, 5, 5);
            if (m_selected) {
                p.setPen(QPen(st.onAccent(), 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p.drawPolyline(QPolygonF({
                    QPointF(box.left() + 5, box.center().y() + 0.5),
                    QPointF(box.left() + 8.5, box.bottom() - 5),
                    QPointF(box.right() - 4.5, box.top() + 5.5),
                }));
            }
        }

        // App icon or monogram tile.
        const QRectF iconRect(48, (height() - 32) / 2.0, 32, 32);
        if (!m_icon.isNull()) {
            const QPixmap pm = m_icon.pixmap(32, 32);
            if (!pm.isNull()) {
                QPainterPath clip;
                clip.addRoundedRect(iconRect, 7, 7);
                p.save();
                p.setClipPath(clip);
                p.drawPixmap(iconRect.toRect(), pm);
                p.restore();
            }
        } else {
            p.setPen(Qt::NoPen);
            p.setBrush(Style::alpha(m_app.kind == "webapp" ? st.accent() : st.inkSoft(), 0.16));
            p.drawRoundedRect(iconRect, 7, 7);
            p.setPen(m_app.kind == "webapp" ? st.accent() : st.ink());
            p.setFont(st.font(14, QFont::DemiBold));
            const QString initial = m_app.name.isEmpty() ? QStringLiteral("?") : m_app.name.left(1).toUpper();
            p.drawText(iconRect, Qt::AlignCenter, initial);
        }

        // Right-side pill: either "Protected" label or interactive "Remove" button.
        const qreal rightReserve = m_app.isProtected ? 98.0 : 106.0;
        if (m_app.isProtected) {
            const QString tag = AppsPage::tr("System");
            p.setFont(st.font(11, QFont::DemiBold));
            const QFontMetricsF fm(p.font());
            const qreal pw = fm.horizontalAdvance(tag) + 18;
            const QRectF pill(width() - pw - 14, (height() - 24) / 2.0, pw, 24);
            p.setPen(QPen(st.line(), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(pill, 12, 12);
            p.setPen(st.inkFaint());
            p.drawText(pill, Qt::AlignCenter, tag);
        } else {
            const QRectF btn = quickRemoveRect();
            const bool overBtn = m_hoverBtn && !m_busy;
            p.setPen(QPen(overBtn ? st.danger() : st.line(), 1));
            p.setBrush(overBtn ? Style::alpha(st.danger(), 0.14) : Style::alpha(st.paperHi(), 0.7));
            p.drawRoundedRect(btn, 7, 7);
            p.setPen(overBtn ? st.danger() : st.inkSoft());
            p.setFont(st.font(12, QFont::DemiBold));
            p.drawText(btn, Qt::AlignCenter, AppsPage::tr("Remove"));
        }

        // Name + kind badge on the top line, detail/package/URL below.
        const qreal textLeft = 92;
        const qreal textRight = width() - rightReserve;
        const QString badge = kindBadgeText(m_app);
        p.setFont(st.font(10, QFont::DemiBold));
        const qreal badgeW = QFontMetricsF(p.font()).horizontalAdvance(badge) + 14;
        const qreal badgeH = 19;

        p.setFont(st.font(14, QFont::DemiBold));
        const QFontMetricsF nameFm(p.font());
        const qreal maxNameW = qMax<qreal>(40, textRight - textLeft - badgeW - 10);
        const QString elidedName = nameFm.elidedText(m_app.name, Qt::ElideRight, maxNameW);
        const qreal actualNameW = qMin(maxNameW, nameFm.horizontalAdvance(elidedName));

        p.setPen(m_app.isProtected ? st.inkSoft() : st.ink());
        p.drawText(QRectF(textLeft, 9, actualNameW + 4, 22), Qt::AlignVCenter | Qt::AlignLeft, elidedName);

        const QRectF badgeRect(textLeft + actualNameW + 8, 11, badgeW, badgeH);
        const QColor badgeTint = m_app.kind == "webapp" ? st.accent()
                               : m_app.kind == "flatpak" ? st.spectrum(3)
                               : st.inkSoft();
        p.setPen(Qt::NoPen);
        p.setBrush(Style::alpha(badgeTint, 0.16));
        p.drawRoundedRect(badgeRect, 9, 9);
        p.setPen(m_app.kind == "webapp" ? st.accent() : st.inkSoft());
        p.setFont(st.font(10, QFont::DemiBold));
        p.drawText(badgeRect, Qt::AlignCenter, badge);

        const QString sub = m_app.detail.isEmpty() ? m_app.target : m_app.detail;
        p.setFont(st.font(12));
        p.setPen(st.inkFaint());
        const QRectF subRect(textLeft, 33, qMax<qreal>(40, textRight - textLeft), 18);
        p.drawText(subRect, Qt::AlignVCenter | Qt::AlignLeft,
                   QFontMetricsF(p.font()).elidedText(sub, Qt::ElideRight, subRect.width()));

        if (hasFocus() && keyboardFocus())
            st.focusRing(p, r, rad);
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        const bool over = !m_app.isProtected && quickRemoveRect().contains(event->position());
        if (over != m_hoverBtn) {
            m_hoverBtn = over;
            update();
        }
        Tactile::mouseMoveEvent(event);
    }

    void leaveEvent(QEvent *event) override {
        m_hoverBtn = false;
        Tactile::leaveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override {
        Tactile::mouseReleaseEvent(event);
        if (m_app.isProtected || m_busy || event->button() != Qt::LeftButton)
            return;
        if (!rect().contains(event->position().toPoint()))
            return;
        if (quickRemoveRect().contains(event->position())) {
            if (onQuickRemove)
                onQuickRemove();
        } else if (onToggle) {
            onToggle();
        }
    }

    void keyPressEvent(QKeyEvent *event) override {
        if (!m_app.isProtected && !m_busy && (event->key() == Qt::Key_Space || event->key() == Qt::Key_Return)) {
            if (onToggle)
                onToggle();
            return;
        }
        Tactile::keyPressEvent(event);
    }

private:
    ManagedApp m_app;
    QIcon m_icon;
    bool m_selected = false;
    bool m_busy = false;
    bool m_hoverBtn = false;
};

} // namespace

AppsPage::AppsPage(OrigamiClient *client, QWidget *parent) : QWidget(parent), m_client(client) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(12);

    // Top search + filter + refresh toolbar.
    auto *toolbar = new QHBoxLayout;
    toolbar->setSpacing(10);
    m_search = paperField(tr("Search apps, webapps or packages…"), this);
    toolbar->addWidget(m_search, 1);

    m_filter = new PaperDropdown(this);
    m_filter->setFixedWidth(180);
    m_filter->setItems({
        {QStringLiteral("all"), tr("All types"), {}},
        {QStringLiteral("webapp"), tr("Webapps"), {}},
        {QStringLiteral("package"), tr("System apps"), {}},
        {QStringLiteral("flatpak"), tr("Flatpaks"), {}},
        {QStringLiteral("local"), tr("Local launchers"), {}},
    });
    m_filter->setCurrent(QStringLiteral("all"));
    toolbar->addWidget(m_filter);

    m_refreshBtn = new PaperButton(tr("Refresh"), false, this);
    toolbar->addWidget(m_refreshBtn);
    root->addLayout(toolbar);

    // Selection & bulk actions bar.
    auto *actionBar = new Card(this);
    auto *actionRow = new QHBoxLayout(actionBar);
    actionRow->setContentsMargins(16, 12, 16, 12);
    actionRow->setSpacing(10);
    m_summary = new Ink({}, 13, QFont::Normal, Ink::Soft, actionBar);
    actionRow->addWidget(m_summary, 1);

    m_selectAllBtn = new PaperButton(tr("Select visible"), false, actionBar);
    m_clearBtn = new PaperButton(tr("Clear"), false, actionBar);
    m_removeBtn = new PaperButton(tr("Remove selected"), true, actionBar);
    actionRow->addWidget(m_selectAllBtn);
    actionRow->addWidget(m_clearBtn);
    actionRow->addWidget(m_removeBtn);
    root->addWidget(actionBar);

    // Inline confirmation banner (hidden until removal is requested).
    m_confirmCard = new Card(this);
    auto *confirmRow = new QHBoxLayout(m_confirmCard);
    confirmRow->setContentsMargins(16, 14, 16, 14);
    confirmRow->setSpacing(12);
    auto *confirmText = new QVBoxLayout;
    confirmText->setSpacing(3);
    m_confirmTitle = new Ink({}, 14, QFont::DemiBold, Ink::Strong, m_confirmCard);
    m_confirmDetail = new Ink({}, 12, QFont::Normal, Ink::Soft, m_confirmCard);
    m_confirmDetail->setWordWrap(true);
    confirmText->addWidget(m_confirmTitle);
    confirmText->addWidget(m_confirmDetail);
    confirmRow->addLayout(confirmText, 1);
    m_cancelBtn = new PaperButton(tr("Cancel"), false, m_confirmCard);
    m_confirmBtn = new PaperButton(tr("Confirm removal"), true, m_confirmCard);
    confirmRow->addWidget(m_cancelBtn);
    confirmRow->addWidget(m_confirmBtn);
    m_confirmCard->setVisible(false);
    root->addWidget(m_confirmCard);

    // List host.
    m_listHost = new QWidget(this);
    m_listLayout = new QVBoxLayout(m_listHost);
    m_listLayout->setContentsMargins(0, 0, 0, 0);
    m_listLayout->setSpacing(6);
    root->addWidget(m_listHost);

    connect(m_search, &QLineEdit::textChanged, this, [this] { rebuild(); });
    connect(m_filter, &PaperDropdown::picked, this, [this](const QString &id) {
        m_kindFilter = id;
        rebuild();
    });
    connect(m_refreshBtn, &PaperButton::clicked, this, [this] {
        if (!m_busy)
            m_client->refreshManagedApps();
    });
    connect(m_selectAllBtn, &PaperButton::clicked, this, &AppsPage::selectVisible);
    connect(m_clearBtn, &PaperButton::clicked, this, &AppsPage::clearSelection);
    connect(m_removeBtn, &PaperButton::clicked, this, &AppsPage::requestRemoval);
    connect(m_cancelBtn, &PaperButton::clicked, this, &AppsPage::cancelRemoval);
    connect(m_confirmBtn, &PaperButton::clicked, this, &AppsPage::confirmRemoval);

    connect(m_client, &OrigamiClient::managedAppsChanged, this, [this] {
        // Prune IDs that no longer exist.
        QSet<QString> existing;
        for (const auto &a : m_client->managedApps())
            existing.insert(a.id);
        m_selected.intersect(existing);
        m_pending.intersect(existing);
        rebuild();
    });
    connect(m_client, &OrigamiClient::appsRemoved, this, [this](bool ok, const QString &summary) {
        m_busy = false;
        if (ok) {
            m_selected.subtract(m_pending);
            m_pending.clear();
            m_confirmCard->setVisible(false);
        }
        rebuild();
        emit said(summary, !ok);
    });

    rebuild();
}

void AppsPage::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    if (!m_loaded) {
        m_loaded = true;
        if (m_client->managedApps().isEmpty())
            m_client->refreshManagedApps();
    }
}

QList<ManagedApp> AppsPage::filteredApps() const {
    const QString q = m_search ? m_search->text().trimmed().toLower() : QString();
    QList<ManagedApp> out;
    for (const auto &a : m_client->managedApps()) {
        if (m_kindFilter == "webapp" && a.kind != "webapp")
            continue;
        if (m_kindFilter == "package" && !a.id.startsWith("pkg:"))
            continue;
        if (m_kindFilter == "flatpak" && a.kind != "flatpak")
            continue;
        if (m_kindFilter == "local" && !a.id.startsWith("local:"))
            continue;
        if (!q.isEmpty()) {
            const bool match = a.name.toLower().contains(q)
                || a.detail.toLower().contains(q)
                || a.target.toLower().contains(q)
                || a.kind.toLower().contains(q);
            if (!match)
                continue;
        }
        out.append(a);
    }
    return out;
}

QList<ManagedApp> AppsPage::resolveItems(const QSet<QString> &ids) const {
    QList<ManagedApp> out;
    for (const auto &a : m_client->managedApps())
        if (!a.isProtected && ids.contains(a.id))
            out.append(a);
    return out;
}

void AppsPage::toggleSelection(const QString &id) {
    if (m_busy)
        return;
    for (const auto &a : m_client->managedApps()) {
        if (a.id == id && a.isProtected)
            return;
    }
    if (m_selected.contains(id))
        m_selected.remove(id);
    else
        m_selected.insert(id);
    m_confirmCard->setVisible(false);
    m_pending.clear();
    rebuild();
}

void AppsPage::selectVisible() {
    if (m_busy)
        return;
    for (const auto &a : filteredApps())
        if (!a.isProtected)
            m_selected.insert(a.id);
    m_confirmCard->setVisible(false);
    m_pending.clear();
    rebuild();
}

void AppsPage::clearSelection() {
    if (m_busy)
        return;
    m_selected.clear();
    m_pending.clear();
    m_confirmCard->setVisible(false);
    rebuild();
}

void AppsPage::requestRemoval() {
    if (m_busy || m_selected.isEmpty())
        return;
    m_pending = m_selected;
    const QList<ManagedApp> items = resolveItems(m_pending);
    if (items.isEmpty())
        return;
    QStringList names;
    bool hasPkg = false;
    for (const auto &a : items) {
        if (names.size() < 4)
            names.append(a.name);
        if (a.id.startsWith("pkg:"))
            hasPkg = true;
    }
    QString preview = names.join(QStringLiteral(", "));
    if (items.size() > 4)
        preview += tr(" and %1 more").arg(items.size() - 4);
    m_confirmTitle->setText(tr("Remove %1 selected item(s)?").arg(items.size()));
    m_confirmDetail->setText(hasPkg
        ? tr("%1 · System packages will ask for admin permission.").arg(preview)
        : preview);
    m_confirmCard->setVisible(true);
    updateActionBar();
}

void AppsPage::requestSingleRemoval(const QString &id) {
    if (m_busy)
        return;
    m_pending = {id};
    const QList<ManagedApp> items = resolveItems(m_pending);
    if (items.isEmpty())
        return;
    const auto &a = items.first();
    m_confirmTitle->setText(tr("Remove %1?").arg(a.name));
    m_confirmDetail->setText(a.id.startsWith("pkg:")
        ? tr("Removes package %1 and unused dependencies (asks for admin permission).").arg(a.target)
        : tr("Removes %1 from your desktop applications.").arg(a.detail.isEmpty() ? a.name : a.detail));
    m_confirmCard->setVisible(true);
    updateActionBar();
}

void AppsPage::cancelRemoval() {
    m_pending.clear();
    m_confirmCard->setVisible(false);
    updateActionBar();
}

void AppsPage::confirmRemoval() {
    if (m_busy)
        return;
    const QList<ManagedApp> items = resolveItems(m_pending);
    if (items.isEmpty()) {
        cancelRemoval();
        return;
    }
    m_busy = true;
    m_confirmCard->setVisible(false);
    rebuild();
    m_client->bulkRemoveApps(items);
}

void AppsPage::updateActionBar() {
    const int shown = int(m_visibleIds.size());
    const int picked = int(m_selected.size());
    if (m_busy) {
        m_summary->setText(tr("Removing selected items through origamid…"));
    } else if (picked > 0) {
        m_summary->setText(tr("%1 shown · %2 selected for removal").arg(shown).arg(picked));
    } else {
        m_summary->setText(tr("%1 shown · Click apps or webapps to select for bulk removal").arg(shown));
    }
    m_selectAllBtn->setVisible(shown > 0 && !m_busy);
    m_clearBtn->setVisible(picked > 0 && !m_busy);
    m_removeBtn->setVisible(picked > 0 || m_busy);
    m_removeBtn->setEnabled(!m_busy && picked > 0);
    m_removeBtn->setText(m_busy ? tr("Removing…") : tr("Remove selected (%1)").arg(picked));
    m_refreshBtn->setEnabled(!m_busy);
    m_confirmBtn->setEnabled(!m_busy);
}

void AppsPage::rebuild() {
    while (QLayoutItem *it = m_listLayout->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    const QList<ManagedApp> apps = filteredApps();
    m_visibleIds.clear();
    for (const auto &a : apps)
        m_visibleIds.append(a.id);

    if (apps.isEmpty()) {
        auto *empty = new Card(m_listHost);
        auto *ec = new QVBoxLayout(empty);
        ec->setContentsMargins(20, 24, 20, 24);
        auto *msg = new Ink(m_client->managedApps().isEmpty()
                                ? tr("No installed apps or webapps found yet.")
                                : tr("No apps or webapps match your filter."),
                            14, QFont::Normal, Ink::Soft, empty);
        msg->setAlignment(Qt::AlignCenter);
        ec->addWidget(msg);
        m_listLayout->addWidget(empty);
    } else {
        for (const auto &a : apps) {
            auto *row = new AppRow(a, m_selected.contains(a.id), m_busy, m_listHost);
            const QString id = a.id;
            row->onToggle = [this, id] { toggleSelection(id); };
            row->onQuickRemove = [this, id] { requestSingleRemoval(id); };
            m_listLayout->addWidget(row);
        }
    }
    updateActionBar();
}
