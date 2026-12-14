#pragma once

#include <QSet>
#include <QWidget>

#include "origamiclient.h"

class Card;
class Ink;
class PaperButton;
class PaperDropdown;
class QLineEdit;
class QVBoxLayout;

// Installed apps, Flatpaks and webapps: filter, multi-select and bulk remove
// through origamid's Rust processor.
class AppsPage : public QWidget {
    Q_OBJECT

public:
    explicit AppsPage(OrigamiClient *client, QWidget *parent = nullptr);

    QSet<QString> selectedIds() const { return m_selected; }
    QStringList visibleIds() const { return m_visibleIds; }
    void toggleSelection(const QString &id);
    void selectVisible();
    void clearSelection();
    void requestRemoval();
    void requestSingleRemoval(const QString &id);
    void confirmRemoval();
    void cancelRemoval();

signals:
    void said(const QString &message, bool problem);

protected:
    void showEvent(QShowEvent *event) override;

private:
    void rebuild();
    void updateActionBar();
    QList<OrigamiClient::ManagedApp> filteredApps() const;
    QList<OrigamiClient::ManagedApp> resolveItems(const QSet<QString> &ids) const;

    OrigamiClient *m_client = nullptr;
    QLineEdit *m_search = nullptr;
    PaperDropdown *m_filter = nullptr;
    PaperButton *m_refreshBtn = nullptr;

    Ink *m_summary = nullptr;
    PaperButton *m_selectAllBtn = nullptr;
    PaperButton *m_clearBtn = nullptr;
    PaperButton *m_removeBtn = nullptr;

    Card *m_confirmCard = nullptr;
    Ink *m_confirmTitle = nullptr;
    Ink *m_confirmDetail = nullptr;
    PaperButton *m_cancelBtn = nullptr;
    PaperButton *m_confirmBtn = nullptr;

    QWidget *m_listHost = nullptr;
    QVBoxLayout *m_listLayout = nullptr;

    QSet<QString> m_selected;
    QSet<QString> m_pending;
    QStringList m_visibleIds;
    QString m_kindFilter = QStringLiteral("all");
    bool m_loaded = false;
    bool m_busy = false;
};
