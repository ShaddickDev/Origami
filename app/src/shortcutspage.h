#pragma once

#include <QMap>
#include <QSet>
#include <QWidget>

#include "origamiclient.h"

class ChipRow;
class Ink;
class PaperButton;
class QLineEdit;
class QVBoxLayout;

// Every shortcut on the desktop (Origami's, Omarchy's, and other apps'/user
// bindings) in collapsible groups. Click any keycap slot to record new keys,
// with conflict detection (Swap / Replace), Backspace to unbind, per-row reset,
// and Reset all.
class ShortcutsView : public QWidget {
    Q_OBJECT

public:
    explicit ShortcutsView(OrigamiClient *client, QWidget *parent = nullptr);
    ~ShortcutsView() override;

    // Converts a Qt key event into a canonical Hyprland shortcut string (or
    // empty when only modifiers / invalid keys were pressed).
    static QString comboFromKey(int key, Qt::KeyboardModifiers mods, quint32 scanCode, bool allowLoneSuper = false,
                                bool *modifierOnly = nullptr, bool *needsModifier = nullptr);
    // Human-readable keycaps for a canonical Hyprland key string.
    static QString formatKeys(const QString &keys);

    // Accessors for tests.
    QLineEdit *searchField() const { return m_search; }
    ChipRow *ownerTabs() const { return m_owners; }
    QString capturingId() const { return m_capturing; }
    QString conflictId() const { return m_conflictOwnerId; }
    void startCapture(const QString &id);
    void stopCapture();

signals:
    void said(const QString &message, bool problem);

protected:
    bool event(QEvent *e) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void rebuild();
    void applyKey(const QString &id, const QString &newKeys);
    void updateCaptureBanner();
    void clearConflict();
    QString groupLabel(const QString &group) const;
    QString ownerLabel(const OrigamiClient::ShortcutEntry &e) const;
    const OrigamiClient::ShortcutEntry *findEntry(const QString &id) const;

    OrigamiClient *m_client;
    QString m_owner = QStringLiteral("origami");
    QSet<QString> m_openGroups{QStringLiteral("origami")};
    QString m_capturing;
    QString m_heldText;
    QString m_captureHint;

    // Pending conflict: m_conflictTargetId wanted m_conflictKeys, held by m_conflictOwnerId.
    QString m_conflictTargetId, m_conflictOwnerId, m_conflictKeys;

    ChipRow *m_owners;
    QLineEdit *m_search;
    PaperButton *m_expandAll;
    PaperButton *m_resetAll;
    QWidget *m_resetConfirm;
    QWidget *m_captureBanner;
    Ink *m_captureTitle, *m_captureDetail;
    QWidget *m_conflictBanner;
    Ink *m_conflictText;
    PaperButton *m_swapBtn, *m_replaceBtn, *m_cancelConflictBtn;
    QVBoxLayout *m_listLayout;
    QWidget *m_listHost;
};
