#pragma once

#include <QImage>
#include <QList>
#include <QPixmap>
#include <QStringList>
#include <QWidget>
#include <functional>

#include "origamiclient.h"

class Ink;
class PaperButton;
class PaperDropdown;
class ProgressLine;
class QHBoxLayout;
class QPlainTextEdit;
class QVBoxLayout;

// Personal Origami Dev AI Prompter: multi-model selector across installed
// Omarchy CLI agents (agy, claude, codex, opencode) and local Ollama, live
// desktop & codebase context injection, and executable Origami actions.
class AiPrompterPage : public QWidget {
    Q_OBJECT

public:
    explicit AiPrompterPage(OrigamiClient *client, QWidget *parent = nullptr,
                            const QString &sessionFileOverride = {});

    void selectModel(const QString &modelId);
    bool isAutoApply() const { return m_autoApply; }
    void setAutoApply(bool on);
    bool sendText(const QString &text);
    void stopActive();
    void clearChat();
    bool pasteFromClipboard();
    bool attachImage(const QImage &image);
    void removePendingImage(int index);
    void clearPendingImages();
    int pendingImageCount() const { return int(m_pendingImages.size()); }
    QStringList pendingImagePaths() const;
    QPlainTextEdit *inputField() const { return m_input; }
    int messageCount() const { return int(m_messages.size()); }
    int visibleMessageCount() const;
    int previousPromptCount() const;
    bool isHistoryExpanded() const { return m_showHistory; }
    void setHistoryExpanded(bool expanded);
    int lastActionsCount() const;
    void applyActionsAt(int messageIndex, std::function<void()> onDone = {});
    QString liveProgressText() const { return m_activeProgress; }
    void startGithubSignIn();
    void pushToMain();
    QString githubButtonText() const;

signals:
    void said(const QString &message, bool problem);
    void settingsReloadNeeded();

protected:
    void showEvent(QShowEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct PendingImage {
        QString path;
        QPixmap preview;
        int width = 0;
        int height = 0;
    };

    struct ChatMessage {
        QString role; // "user" or "assistant"
        QString content;
        QStringList images;
        QString provider;
        QString model;
        QString modelLabel;
        QString contextSummary;
        qint64 elapsedMs = 0;
        bool error = false;
        QList<OrigamiClient::AiAction> actions;
        bool actionsApplied = false;
        QString actionResult;
    };

    void startModelRefresh();
    void rebuildModels();
    void rebuildMessages();
    QWidget *buildMessageCard(int index, QWidget *parent);
    int currentTurnStartIndex() const;
    void rebuildAttachmentStrip();
    void updateStatus();
    void updateGithubControls();
    void restyleComposer();
    void loadSession();
    void saveSession() const;
    void syncTogglePills();
    void startDevRelaunch();
    QString sessionFilePath() const;
    QString attachmentsDirPath() const;
    void removeOwnedAttachment(const QString &path) const;
    const OrigamiClient::AiModel *currentModel() const;

    OrigamiClient *m_client = nullptr;
    PaperDropdown *m_providerDrop = nullptr;
    PaperDropdown *m_modelDrop = nullptr;
    PaperButton *m_refreshBtn = nullptr;
    PaperButton *m_clearBtn = nullptr;

    PaperButton *m_desktopToggle = nullptr;
    PaperButton *m_codebaseToggle = nullptr;
    PaperButton *m_autoApplyToggle = nullptr;
    Ink *m_contextLabel = nullptr;

    QWidget *m_feedHost = nullptr;
    QVBoxLayout *m_feedLayout = nullptr;

    QWidget *m_attachHost = nullptr;
    QHBoxLayout *m_attachLayout = nullptr;
    QPlainTextEdit *m_input = nullptr;
    Ink *m_status = nullptr;
    PaperButton *m_ghAuthBtn = nullptr;
    PaperButton *m_pushMainBtn = nullptr;
    PaperButton *m_sendBtn = nullptr;
    PaperButton *m_stopBtn = nullptr;

    QString m_sessionFileOverride;
    QString m_providerFilter = QStringLiteral("all");
    QString m_selectedModelId;
    QString m_activeRequestId;
    QString m_activeProgress;
    QString m_ghAuthCode;
    QString m_ghBtnText;
    QString m_pushProgress;
    ProgressLine *m_pendingProgress = nullptr;
    QList<PendingImage> m_pendingImages;
    QList<ChatMessage> m_messages;
    bool m_includeDesktop = true;
    bool m_includeCodebase = true;
    bool m_autoApply = false;
    bool m_showHistory = false;
    bool m_loaded = false;
    bool m_loadingModels = false;
    bool m_relaunching = false;
    bool m_ghLoggingIn = false;
    bool m_pushingMain = false;
    bool m_pushAfterAuth = false;
    int m_reqCounter = 0;
};
