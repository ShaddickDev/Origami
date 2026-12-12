#include "shortcutspage.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QHash>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QVBoxLayout>

#include "chrome.h"
#include "displaymanager.h"
#include "prismmark.h"
#include "style.h"
#include "wallpaperpage.h"

using Entry = OrigamiClient::ShortcutEntry;

namespace {

QString prettyPart(const QString &part) {
    const QString up = part.trimmed().toUpper();
    if (up == "SUPER")
        return QStringLiteral("Super");
    if (up == "CTRL")
        return QStringLiteral("Ctrl");
    if (up == "ALT")
        return QStringLiteral("Alt");
    if (up == "SHIFT")
        return QStringLiteral("Shift");
    if (up == "SUPER_L")
        return QStringLiteral("Super (tap)");
    if (up == "SUPER_R")
        return QStringLiteral("Right Super");
    if (up == "RETURN")
        return QStringLiteral("Enter");
    if (up == "SPACE")
        return QStringLiteral("Space");
    if (up == "ESCAPE")
        return QStringLiteral("Esc");
    if (up == "BACKSPACE")
        return QStringLiteral("Backspace");
    if (up == "DELETE")
        return QStringLiteral("Del");
    if (up == "TAB")
        return QStringLiteral("Tab");
    if (up == "PERIOD")
        return QStringLiteral(".");
    if (up == "COMMA")
        return QStringLiteral(",");
    if (up == "SLASH")
        return QStringLiteral("/");
    if (up == "BACKSLASH")
        return QStringLiteral("\\");
    if (up == "MINUS")
        return QStringLiteral("-");
    if (up == "EQUAL")
        return QStringLiteral("=");
    if (up == "GRAVE")
        return QStringLiteral("`");
    if (up == "BRACKETLEFT")
        return QStringLiteral("[");
    if (up == "BRACKETRIGHT")
        return QStringLiteral("]");
    if (up == "SEMICOLON")
        return QStringLiteral(";");
    if (up == "APOSTROPHE")
        return QStringLiteral("'");
    if (up == "LEFT")
        return QStringLiteral("←");
    if (up == "RIGHT")
        return QStringLiteral("→");
    if (up == "UP")
        return QStringLiteral("↑");
    if (up == "DOWN")
        return QStringLiteral("↓");
    if (up == "PAGE_UP")
        return QStringLiteral("PgUp");
    if (up == "PAGE_DOWN")
        return QStringLiteral("PgDn");
    if (up == "PRINT")
        return QStringLiteral("PrtSc");
    if (up.startsWith("XF86"))
        return up.mid(4);
    return part.trimmed();
}

// A single keycap slot button: displays the formatted shortcut (or "Press keys…"
// while recording) with tactile paper styling.
class KeySlot : public Tactile {
public:
    KeySlot(const QString &label, bool active, bool conflicted, bool empty, QWidget *parent = nullptr)
        : Tactile(parent), m_label(label), m_active(active), m_conflicted(conflicted), m_empty(empty) {
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setFixedHeight(32);
        setMinimumWidth(140);
        setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    }

    QSize sizeHint() const override {
        const QFontMetrics fm(Style::get().font(12, QFont::DemiBold));
        return {qMax(140, fm.horizontalAdvance(m_label) + 28), 32};
    }

    std::function<void()> onClick;

protected:
    void paintEvent(QPaintEvent *) override {
        const Style &st = Style::get();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        const qreal rad = qMin<qreal>(st.radius(), 7);
        const QColor border = m_active       ? st.accent()
                              : m_conflicted ? st.danger()
                              : m_hover.value() > 0.1 ? Style::mix(st.line(), st.accent(), 0.5)
                                                      : st.line();
        const QColor fill = m_active ? Style::alpha(st.accent(), 0.16)
                                     : Style::mix(st.paper(), st.paperHi(), 0.5 + 0.5 * m_hover.value());
        p.setPen(QPen(border, m_active || m_conflicted ? 1.8 : 1.0));
        p.setBrush(fill);
        p.drawRoundedRect(r, rad, rad);

        p.setFont(st.font(12, m_active ? QFont::Bold : QFont::DemiBold));
        p.setPen(m_active ? st.accent() : m_empty ? st.inkFaint() : st.ink());
        p.drawText(r.adjusted(10, 0, -10, 0), Qt::AlignCenter, m_label);
    }

    void mouseReleaseEvent(QMouseEvent *e) override {
        Tactile::mouseReleaseEvent(e);
        if (rect().contains(e->position().toPoint()) && onClick)
            onClick();
    }

    void keyPressEvent(QKeyEvent *e) override {
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space) {
            if (onClick)
                onClick();
            return;
        }
        Tactile::keyPressEvent(e);
    }

private:
    QString m_label;
    bool m_active, m_conflicted, m_empty;
};

} // namespace

QString ShortcutsView::formatKeys(const QString &keys) {
    if (keys.trimmed().isEmpty())
        return QString();
    const QStringList parts = keys.split('+', Qt::SkipEmptyParts);
    if (parts.size() == 2 && parts[0].trimmed().compare("SUPER", Qt::CaseInsensitive) == 0
        && parts[1].trimmed().compare("Super_L", Qt::CaseInsensitive) == 0)
        return QStringLiteral("Super (tap)");
    QStringList nice;
    for (const QString &p : parts)
        nice << prettyPart(p);
    return nice.join(QStringLiteral(" + "));
}

QString ShortcutsView::comboFromKey(int key, Qt::KeyboardModifiers mods, quint32 scanCode, bool allowLoneSuper,
                                    bool *modifierOnly, bool *needsModifier) {
    if (modifierOnly)
        *modifierOnly = false;
    if (needsModifier)
        *needsModifier = false;

    QStringList held;
    if (mods & Qt::MetaModifier)
        held << QStringLiteral("SUPER");
    if (mods & Qt::ControlModifier)
        held << QStringLiteral("CTRL");
    if (mods & Qt::AltModifier)
        held << QStringLiteral("ALT");
    if (mods & Qt::ShiftModifier)
        held << QStringLiteral("SHIFT");

    if (allowLoneSuper && (key == Qt::Key_Super_L || key == Qt::Key_Meta))
        return QStringLiteral("SUPER + Super_L");

    switch (key) {
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Meta:
    case Qt::Key_Alt:
    case Qt::Key_Super_L:
    case Qt::Key_Super_R:
    case Qt::Key_Hyper_L:
    case Qt::Key_Hyper_R:
    case Qt::Key_AltGr:
    case Qt::Key_CapsLock:
    case Qt::Key_NumLock:
        if (modifierOnly)
            *modifierOnly = true;
        return {};
    default:
        break;
    }

    static const QHash<int, QString> names{
        {Qt::Key_Return, "RETURN"},
        {Qt::Key_Enter, "RETURN"},
        {Qt::Key_Tab, "TAB"},
        {Qt::Key_Backtab, "TAB"},
        {Qt::Key_Space, "SPACE"},
        {Qt::Key_Escape, "ESCAPE"},
        {Qt::Key_Backspace, "BACKSPACE"},
        {Qt::Key_Delete, "DELETE"},
        {Qt::Key_Insert, "INSERT"},
        {Qt::Key_Home, "HOME"},
        {Qt::Key_End, "END"},
        {Qt::Key_PageUp, "PAGE_UP"},
        {Qt::Key_PageDown, "PAGE_DOWN"},
        {Qt::Key_Left, "LEFT"},
        {Qt::Key_Right, "RIGHT"},
        {Qt::Key_Up, "UP"},
        {Qt::Key_Down, "DOWN"},
        {Qt::Key_Minus, "MINUS"},
        {Qt::Key_Equal, "EQUAL"},
        {Qt::Key_Comma, "COMMA"},
        {Qt::Key_Period, "PERIOD"},
        {Qt::Key_Slash, "SLASH"},
        {Qt::Key_Backslash, "BACKSLASH"},
        {Qt::Key_Semicolon, "SEMICOLON"},
        {Qt::Key_Apostrophe, "APOSTROPHE"},
        {Qt::Key_BracketLeft, "BRACKETLEFT"},
        {Qt::Key_BracketRight, "BRACKETRIGHT"},
        {Qt::Key_QuoteLeft, "GRAVE"},
        {Qt::Key_Print, "PRINT"},
        {Qt::Key_Pause, "PAUSE"},
        {Qt::Key_ScrollLock, "SCROLL_LOCK"},
        {Qt::Key_Menu, "MENU"},
        {Qt::Key_VolumeUp, "XF86AUDIORAISEVOLUME"},
        {Qt::Key_VolumeDown, "XF86AUDIOLOWERVOLUME"},
        {Qt::Key_VolumeMute, "XF86AUDIOMUTE"},
        {Qt::Key_MicMute, "XF86AUDIOMICMUTE"},
        {Qt::Key_MediaPlay, "XF86AUDIOPLAY"},
        {Qt::Key_MediaTogglePlayPause, "XF86AUDIOPLAY"},
        {Qt::Key_MediaPause, "XF86AUDIOPAUSE"},
        {Qt::Key_MediaNext, "XF86AUDIONEXT"},
        {Qt::Key_MediaPrevious, "XF86AUDIOPREV"},
        {Qt::Key_MediaStop, "XF86AUDIOSTOP"},
        {Qt::Key_MonBrightnessUp, "XF86MONBRIGHTNESSUP"},
        {Qt::Key_MonBrightnessDown, "XF86MONBRIGHTNESSDOWN"},
        {Qt::Key_KeyboardBrightnessUp, "XF86KBDBRIGHTNESSUP"},
        {Qt::Key_KeyboardBrightnessDown, "XF86KBDBRIGHTNESSDOWN"},
        {Qt::Key_Calculator, "XF86CALCULATOR"},
        {Qt::Key_Eject, "XF86EJECT"},
    };

    QString name;
    if (key >= Qt::Key_A && key <= Qt::Key_Z)
        name = QString(QChar('A' + (key - Qt::Key_A)));
    else if (key >= Qt::Key_0 && key <= Qt::Key_9)
        name = QString(QChar('0' + (key - Qt::Key_0)));
    else if (key >= Qt::Key_F1 && key <= Qt::Key_F24)
        name = QStringLiteral("F") + QString::number(key - Qt::Key_F1 + 1);
    else
        name = names.value(key);

    if (key == Qt::Key_Backtab && !held.contains(QStringLiteral("SHIFT")))
        held << QStringLiteral("SHIFT");
    if (name.isEmpty() && scanCode > 0)
        name = QStringLiteral("code:") + QString::number(scanCode);
    if (name.isEmpty())
        return {};

    const bool standsAlone = name.startsWith(QLatin1String("XF86")) || name == QLatin1String("PRINT")
                             || name == QLatin1String("PAUSE") || name == QLatin1String("SCROLL_LOCK")
                             || (name.startsWith('F') && name.size() > 1 && name.mid(1).toInt() > 0);
    if (held.isEmpty() && !standsAlone) {
        if (needsModifier)
            *needsModifier = true;
        return {};
    }
    held << name;
    return held.join(QStringLiteral(" + "));
}

ShortcutsView::ShortcutsView(OrigamiClient *client, QWidget *parent) : QWidget(parent), m_client(client) {
    setFocusPolicy(Qt::StrongFocus);
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);

    // Top controls: owner tabs + search + expand/collapse + reset all.
    auto *topRow = new QHBoxLayout;
    topRow->setSpacing(10);
    m_owners = new ChipRow(this);
    m_owners->setAccessibleName(tr("Whose shortcuts"));
    topRow->addWidget(m_owners, 1);
    m_expandAll = new PaperButton(tr("Open all"), false, this);
    m_resetAll = new PaperButton(tr("Reset all"), false, this);
    topRow->addWidget(m_expandAll);
    topRow->addWidget(m_resetAll);
    col->addLayout(topRow);

    m_search = paperField(tr("Filter shortcuts by action or key…"), this);
    m_search->setClearButtonEnabled(true);
    col->addWidget(m_search);

    // Inline confirmation for Reset all.
    m_resetConfirm = new Card(this);
    auto *rc = new QHBoxLayout(m_resetConfirm);
    rc->setContentsMargins(18, 12, 18, 12);
    rc->setSpacing(10);
    auto *rcText = new Ink(tr("Put every shortcut back to its default keys?"), 13, QFont::DemiBold);
    rcText->setWordWrap(true);
    rc->addWidget(rcText, 1);
    auto *rcYes = new PaperButton(tr("Reset all"), true, m_resetConfirm);
    auto *rcNo = new PaperButton(tr("Keep mine"), false, m_resetConfirm);
    rc->addWidget(rcYes);
    rc->addWidget(rcNo);
    m_resetConfirm->hide();
    col->addWidget(m_resetConfirm);

    // Active key capture banner.
    m_captureBanner = new Card(this);
    auto *cb = new QHBoxLayout(m_captureBanner);
    cb->setContentsMargins(18, 12, 18, 12);
    cb->setSpacing(12);
    auto *cbCol = new QVBoxLayout;
    cbCol->setSpacing(2);
    m_captureTitle = new Ink(QString(), 14, QFont::DemiBold);
    m_captureDetail = new Ink(QString(), 12, QFont::Normal, Ink::Soft);
    cbCol->addWidget(m_captureTitle);
    cbCol->addWidget(m_captureDetail);
    cb->addLayout(cbCol, 1);
    auto *cancelCap = new PaperButton(tr("Cancel"), false, m_captureBanner);
    cb->addWidget(cancelCap);
    m_captureBanner->hide();
    col->addWidget(m_captureBanner);

    // Conflict resolution banner (Swap / Replace / Cancel).
    m_conflictBanner = new Card(this);
    auto *cf = new QHBoxLayout(m_conflictBanner);
    cf->setContentsMargins(18, 12, 18, 12);
    cf->setSpacing(10);
    m_conflictText = new Ink(QString(), 13, QFont::DemiBold);
    m_conflictText->setWordWrap(true);
    cf->addWidget(m_conflictText, 1);
    m_swapBtn = new PaperButton(tr("Swap"), true, m_conflictBanner);
    m_replaceBtn = new PaperButton(tr("Replace"), false, m_conflictBanner);
    m_cancelConflictBtn = new PaperButton(tr("Cancel"), false, m_conflictBanner);
    cf->addWidget(m_swapBtn);
    cf->addWidget(m_replaceBtn);
    cf->addWidget(m_cancelConflictBtn);
    m_conflictBanner->hide();
    col->addWidget(m_conflictBanner);

    m_listHost = new QWidget(this);
    m_listLayout = new QVBoxLayout(m_listHost);
    m_listLayout->setContentsMargins(0, 0, 0, 0);
    m_listLayout->setSpacing(10);
    col->addWidget(m_listHost);

    connect(m_owners, &ChipRow::picked, this, [this](const QString &id) {
        m_owner = id;
        m_owners->setCurrent(id);
        rebuild();
    });
    connect(m_search, &QLineEdit::textChanged, this, &ShortcutsView::rebuild);
    connect(m_expandAll, &PaperButton::clicked, this, [this] {
        if (!m_openGroups.isEmpty()) {
            m_openGroups.clear();
        } else {
            for (const Entry &e : m_client->shortcuts())
                m_openGroups.insert(e.group);
        }
        rebuild();
    });
    connect(m_resetAll, &PaperButton::clicked, this, [this] { m_resetConfirm->setVisible(!m_resetConfirm->isVisible()); });
    connect(rcNo, &PaperButton::clicked, this, [this] { m_resetConfirm->hide(); });
    connect(rcYes, &PaperButton::clicked, this, [this] {
        m_resetConfirm->hide();
        clearConflict();
        stopCapture();
        m_client->resetShortcuts();
    });
    connect(cancelCap, &PaperButton::clicked, this, &ShortcutsView::stopCapture);
    connect(m_cancelConflictBtn, &PaperButton::clicked, this, &ShortcutsView::clearConflict);
    connect(m_swapBtn, &PaperButton::clicked, this, [this] {
        const Entry *target = findEntry(m_conflictTargetId);
        const Entry *owner = findEntry(m_conflictOwnerId);
        if (target && owner) {
            QMap<QString, QString> changes;
            changes.insert(target->id, m_conflictKeys);
            changes.insert(owner->id, target->keys);
            clearConflict();
            m_client->applyShortcuts(changes);
        } else {
            clearConflict();
        }
    });
    connect(m_replaceBtn, &PaperButton::clicked, this, [this] {
        const Entry *target = findEntry(m_conflictTargetId);
        const Entry *owner = findEntry(m_conflictOwnerId);
        if (target && owner) {
            QMap<QString, QString> changes;
            changes.insert(target->id, m_conflictKeys);
            changes.insert(owner->id, QString());
            clearConflict();
            m_client->applyShortcuts(changes);
        } else {
            clearConflict();
        }
    });

    connect(client, &OrigamiClient::shortcutsChanged, this, &ShortcutsView::rebuild);
    connect(client, &OrigamiClient::shortcutsDone, this, [this](bool ok, const QString &error) {
        if (!ok)
            emit said(error.isEmpty() ? tr("Couldn't save that shortcut") : error, true);
        else
            emit said(tr("Shortcuts updated"), false);
    });
    rebuild();
}

ShortcutsView::~ShortcutsView() { stopCapture(); }

void ShortcutsView::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    m_client->refreshShortcuts();
}

void ShortcutsView::hideEvent(QHideEvent *event) {
    stopCapture();
    QWidget::hideEvent(event);
}

bool ShortcutsView::event(QEvent *e) {
    if (e->type() == QEvent::ShortcutOverride && !m_capturing.isEmpty()) {
        e->accept();
        return true;
    }
    return QWidget::event(e);
}

void ShortcutsView::startCapture(const QString &id) {
    clearConflict();
    m_capturing = id;
    m_heldText.clear();
    m_captureHint.clear();
    m_client->setShortcutCapture(true);
    setFocus(Qt::OtherFocusReason);
    updateCaptureBanner();
    rebuild();
}

void ShortcutsView::stopCapture() {
    if (m_capturing.isEmpty())
        return;
    m_capturing.clear();
    m_heldText.clear();
    m_captureHint.clear();
    m_client->setShortcutCapture(false);
    m_captureBanner->hide();
    rebuild();
}

void ShortcutsView::clearConflict() {
    m_conflictTargetId.clear();
    m_conflictOwnerId.clear();
    m_conflictKeys.clear();
    m_conflictBanner->hide();
}

void ShortcutsView::updateCaptureBanner() {
    const Entry *e = findEntry(m_capturing);
    if (!e) {
        m_captureBanner->hide();
        return;
    }
    m_captureTitle->setText(tr("Press new keys for %1").arg(e->description));
    if (!m_captureHint.isEmpty())
        m_captureDetail->setText(m_captureHint);
    else if (!m_heldText.isEmpty())
        m_captureDetail->setText(m_heldText + QStringLiteral(" + …"));
    else
        m_captureDetail->setText(tr("Press a shortcut · Backspace to unbind · Esc to cancel"));
    m_captureBanner->show();
}

void ShortcutsView::keyPressEvent(QKeyEvent *event) {
    if (m_capturing.isEmpty()) {
        QWidget::keyPressEvent(event);
        return;
    }
    if (event->isAutoRepeat()) {
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
        stopCapture();
        event->accept();
        return;
    }
    if ((event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete) && event->modifiers() == Qt::NoModifier) {
        const QString id = m_capturing;
        stopCapture();
        applyKey(id, QString());
        event->accept();
        return;
    }

    const Entry *cur = findEntry(m_capturing);
    const bool allowLoneSuper = cur && cur->special == QLatin1String("spotlight-tap");
    bool modOnly = false;
    bool needsMod = false;
    const QString combo = comboFromKey(event->key(), event->modifiers(), event->nativeScanCode(), allowLoneSuper,
                                       &modOnly, &needsMod);
    if (modOnly) {
        QStringList held;
        if (event->modifiers() & Qt::MetaModifier || event->key() == Qt::Key_Super_L || event->key() == Qt::Key_Meta)
            held << QStringLiteral("Super");
        if (event->modifiers() & Qt::ControlModifier || event->key() == Qt::Key_Control)
            held << QStringLiteral("Ctrl");
        if (event->modifiers() & Qt::AltModifier || event->key() == Qt::Key_Alt)
            held << QStringLiteral("Alt");
        if (event->modifiers() & Qt::ShiftModifier || event->key() == Qt::Key_Shift)
            held << QStringLiteral("Shift");
        m_heldText = held.join(QStringLiteral(" + "));
        m_captureHint.clear();
        updateCaptureBanner();
        event->accept();
        return;
    }
    if (needsMod) {
        m_captureHint = tr("Include Super, Ctrl or Alt so typing still works.");
        updateCaptureBanner();
        event->accept();
        return;
    }
    if (!combo.isEmpty()) {
        const QString id = m_capturing;
        stopCapture();
        applyKey(id, combo);
        event->accept();
        return;
    }
    event->accept();
}

void ShortcutsView::keyReleaseEvent(QKeyEvent *event) {
    if (!m_capturing.isEmpty()) {
        m_heldText.clear();
        updateCaptureBanner();
        event->accept();
        return;
    }
    QWidget::keyReleaseEvent(event);
}

void ShortcutsView::applyKey(const QString &id, const QString &newKeys) {
    const Entry *target = findEntry(id);
    if (!target)
        return;
    if (newKeys == target->keys)
        return;
    if (!newKeys.isEmpty()) {
        // Check if another binding already uses these exact keys.
        for (const Entry &other : m_client->shortcuts()) {
            if (other.id != target->id && !other.keys.isEmpty() && other.keys == newKeys) {
                m_conflictTargetId = target->id;
                m_conflictOwnerId = other.id;
                m_conflictKeys = newKeys;
                m_conflictText->setText(tr("%1 is already used by %2 (%3). Swap their keys or replace it?")
                                            .arg(formatKeys(newKeys), other.description, ownerLabel(other)));
                m_swapBtn->setVisible(!target->keys.isEmpty());
                m_conflictBanner->show();
                return;
            }
        }
    }
    m_client->applyShortcuts({{id, newKeys}});
}

const Entry *ShortcutsView::findEntry(const QString &id) const {
    for (const Entry &e : m_client->shortcuts())
        if (e.id == id)
            return &e;
    return nullptr;
}

QString ShortcutsView::groupLabel(const QString &group) const {
    if (group == "origami")
        return tr("Origami");
    if (group == "windows")
        return tr("Windows & workspaces");
    if (group == "apps")
        return tr("Apps");
    if (group == "system")
        return tr("System");
    if (group == "media")
        return tr("Media & hardware");
    if (group == "input")
        return tr("Typing & input");
    if (group == "yours")
        return tr("Your bindings");
    if (group.startsWith("app:")) {
        QString name = group.mid(4);
        if (!name.isEmpty())
            name[0] = name[0].toUpper();
        return name;
    }
    return tr("Other");
}

QString ShortcutsView::ownerLabel(const Entry &e) const {
    if (e.owner == "origami")
        return tr("Origami");
    if (e.owner == "omarchy")
        return tr("Omarchy");
    return groupLabel(e.group);
}

void ShortcutsView::rebuild() {
    while (QLayoutItem *it = m_listLayout->takeAt(0)) {
        if (QWidget *w = it->widget())
            w->deleteLater();
        delete it;
    }

    const QList<Entry> &all = m_client->shortcuts();

    // Detect conflicts: entries sharing the same non-empty keys.
    QHash<QString, QList<const Entry *>> byKeys;
    for (const Entry &e : all)
        if (!e.keys.isEmpty())
            byKeys[e.keys].append(&e);

    auto clashesOf = [&](const Entry &e) -> QList<const Entry *> {
        QList<const Entry *> out;
        if (e.keys.isEmpty())
            return out;
        for (const Entry *o : byKeys.value(e.keys))
            if (o->id != e.id)
                out.append(o);
        return out;
    };

    int nOrigami = 0, nOmarchy = 0, nOther = 0, nConflicts = 0, nModified = 0;
    for (const Entry &e : all) {
        if (e.owner == "origami")
            ++nOrigami;
        else if (e.owner == "omarchy")
            ++nOmarchy;
        else
            ++nOther;
        if (!clashesOf(e).isEmpty())
            ++nConflicts;
        if (e.modified)
            ++nModified;
    }

    m_owners->setChips({
        {"origami", tr("Origami (%1)").arg(nOrigami)},
        {"omarchy", tr("Omarchy (%1)").arg(nOmarchy)},
        {"other", tr("Other (%1)").arg(nOther)},
        {"conflicts", tr("Conflicts (%1)").arg(nConflicts)},
    });
    m_owners->setCurrent(m_owner);
    m_resetAll->setVisible(nModified > 0);

    const QString q = m_search->text().trimmed().toLower();
    const bool forceOpen = !q.isEmpty() || m_owner == "conflicts";

    // Group matching entries.
    QMap<QString, QList<const Entry *>> grouped;
    for (const Entry &e : all) {
        const bool conflicted = !clashesOf(e).isEmpty();
        if (!q.isEmpty()) {
            const bool match = e.description.toLower().contains(q) || e.keys.toLower().contains(q)
                               || formatKeys(e.keys).toLower().contains(q) || groupLabel(e.group).toLower().contains(q);
            if (!match)
                continue;
        } else if (m_owner == "conflicts") {
            if (!conflicted)
                continue;
        } else if (e.owner != m_owner) {
            continue;
        }
        grouped[e.group].append(&e);
    }

    if (grouped.isEmpty()) {
        auto *emptyCard = new Card(m_listHost);
        auto *ec = new QVBoxLayout(emptyCard);
        ec->setContentsMargins(20, 18, 20, 18);
        auto *msg = new Ink(m_owner == "conflicts" ? tr("No shortcut conflicts.")
                            : !q.isEmpty()         ? tr("No shortcuts match \"%1\".").arg(m_search->text().trimmed())
                                                   : tr("No shortcuts in this group yet."),
                            13, QFont::Normal, Ink::Soft);
        ec->addWidget(msg);
        m_listLayout->addWidget(emptyCard);
        m_expandAll->setVisible(false);
        return;
    }

    m_expandAll->setVisible(!forceOpen);
    m_expandAll->setText(m_openGroups.isEmpty() ? tr("Open all") : tr("Close all"));

    static const QStringList kOrder{"origami", "windows", "apps", "system", "media", "input", "yours", "other"};
    QStringList order;
    for (const QString &g : kOrder)
        if (grouped.contains(g))
            order << g;
    for (auto it = grouped.cbegin(); it != grouped.cend(); ++it)
        if (!order.contains(it.key()))
            order << it.key();

    for (const QString &group : order) {
        const QList<const Entry *> &items = grouped[group];
        const bool open = forceOpen || m_openGroups.contains(group);
        int gChanged = 0, gConflicts = 0;
        for (const Entry *e : items) {
            if (e->modified)
                ++gChanged;
            if (!clashesOf(*e).isEmpty())
                ++gConflicts;
        }

        auto *card = new Card(m_listHost);
        auto *vc = new QVBoxLayout(card);
        vc->setContentsMargins(20, 14, 20, 14);
        vc->setSpacing(10);

        // Collapsible group header row.
        auto *hdr = new QHBoxLayout;
        hdr->setSpacing(10);
        const QString arrow = open ? QStringLiteral("▾ ") : QStringLiteral("▸ ");
        auto *titleBtn = new PaperButton(arrow + groupLabel(group), false, card);
        hdr->addWidget(titleBtn);
        QString meta = tr("%1 shortcuts").arg(items.size());
        if (gChanged > 0)
            meta += tr(" · %1 changed").arg(gChanged);
        if (gConflicts > 0)
            meta += tr(" · %1 conflicts").arg(gConflicts);
        auto *metaInk = new Ink(meta, 12, QFont::Normal, Ink::Soft);
        hdr->addWidget(metaInk, 1);
        vc->addLayout(hdr);

        connect(titleBtn, &PaperButton::clicked, this, [this, group] {
            if (m_openGroups.contains(group))
                m_openGroups.remove(group);
            else
                m_openGroups.insert(group);
            rebuild();
        });

        if (open) {
            for (const Entry *e : items) {
                const QList<const Entry *> clashes = clashesOf(*e);
                const bool active = (m_capturing == e->id);
                auto *row = new QHBoxLayout;
                row->setSpacing(12);

                auto *left = new QVBoxLayout;
                left->setSpacing(2);
                auto *desc = new Ink(e->description, 13, QFont::DemiBold);
                desc->setWordWrap(true);
                left->addWidget(desc);
                if (!clashes.isEmpty()) {
                    QStringList names;
                    for (const Entry *c : clashes)
                        names << tr("%1 (%2)").arg(c->description, ownerLabel(*c));
                    auto *warn = new Ink(tr("%1 also does %2").arg(formatKeys(e->keys), names.join(QStringLiteral(", "))),
                                         11, QFont::Normal, Ink::Soft);
                    warn->setWordWrap(true);
                    left->addWidget(warn);
                }
                row->addLayout(left, 1);

                if (e->modified) {
                    auto *reset = new PaperButton(tr("Reset"), false, card);
                    const QString id = e->id;
                    const QString def = e->defaultKeys;
                    connect(reset, &PaperButton::clicked, this, [this, id, def] { applyKey(id, def); });
                    row->addWidget(reset);
                }

                const QString slotText = active ? tr("Press keys…")
                                         : e->keys.isEmpty() ? tr("Unbound")
                                                             : formatKeys(e->keys);
                auto *slot = new KeySlot(slotText, active, !clashes.isEmpty(), e->keys.isEmpty(), card);
                slot->setObjectName(QStringLiteral("slot:") + e->id);
                const QString id = e->id;
                slot->onClick = [this, id] {
                    if (m_capturing == id)
                        stopCapture();
                    else
                        startCapture(id);
                };
                row->addWidget(slot);
                vc->addLayout(row);
            }
        }
        m_listLayout->addWidget(card);
    }
}
