#include "aiprompterpage.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QShowEvent>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include "chrome.h"
#include "displaymanager.h"
#include "prismmark.h"
#include "style.h"

// Strictly single-line, right-elided progress feed label so long agent lines
// update live in place without wrapping or widening the card.
class ProgressLine : public QWidget {
public:
    explicit ProgressLine(const QString &text, QWidget *parent = nullptr)
        : QWidget(parent), m_text(text) {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        restyle();
        connect(&Style::get(), &Style::changed, this, &ProgressLine::restyle);
    }

    void setText(const QString &text) {
        if (m_text == text)
            return;
        m_text = text;
        setToolTip(m_text);
        update();
    }

    QString text() const { return m_text; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setFont(font());
        p.setPen(Style::get().inkFaint());
        const QString elided = fontMetrics().elidedText(m_text, Qt::ElideRight, width());
        p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, elided);
    }

private:
    void restyle() {
        setFont(Style::get().font(12, QFont::Normal));
        setFixedHeight(fontMetrics().height() + 2);
        update();
    }

    QString m_text;
};

namespace {

using AiModel = OrigamiClient::AiModel;
using AiAction = OrigamiClient::AiAction;

QString providerTitle(const QString &provider) {
    if (provider == "agy")
        return QStringLiteral("Antigravity");
    if (provider == "claude")
        return QStringLiteral("Claude");
    if (provider == "codex")
        return QStringLiteral("Codex");
    if (provider == "opencode")
        return QStringLiteral("OpenCode");
    if (provider == "ollama")
        return QStringLiteral("Ollama");
    return provider;
}

// A compact pill toggle button for context switches.
class TogglePill : public PaperButton {
public:
    TogglePill(const QString &label, bool on, QWidget *parent = nullptr)
        : PaperButton(QString(), on, parent), m_label(label), m_on(on) {
        syncText();
    }
    bool isOn() const { return m_on; }
    void setOn(bool on) {
        m_on = on;
        syncText();
    }

private:
    void syncText() {
        setText(QStringLiteral("%1: %2").arg(m_label, m_on ? QStringLiteral("ON") : QStringLiteral("OFF")));
    }
    QString m_label;
    bool m_on = false;
};

} // namespace

AiPrompterPage::AiPrompterPage(OrigamiClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(12);

    // Top configuration card: provider filter, model picker, context toggles.
    auto *topCard = new Card(this);
    auto *topCol = new QVBoxLayout(topCard);
    topCol->setContentsMargins(16, 14, 16, 14);
    topCol->setSpacing(10);

    auto *modelRow = new QHBoxLayout;
    modelRow->setSpacing(10);

    m_providerDrop = new PaperDropdown(topCard);
    m_providerDrop->setFixedWidth(165);
    m_providerDrop->setItems({
        {QStringLiteral("all"), QStringLiteral("All providers"), {}},
        {QStringLiteral("agy"), QStringLiteral("Antigravity"), QStringLiteral("agy")},
        {QStringLiteral("claude"), QStringLiteral("Claude Code"), QStringLiteral("claude")},
        {QStringLiteral("codex"), QStringLiteral("Codex"), QStringLiteral("codex")},
        {QStringLiteral("opencode"), QStringLiteral("OpenCode"), QStringLiteral("opencode")},
        {QStringLiteral("ollama"), QStringLiteral("Local Ollama"), QStringLiteral("ollama")},
    });
    m_providerDrop->setCurrent(QStringLiteral("all"));
    modelRow->addWidget(m_providerDrop);

    m_modelDrop = new PaperDropdown(topCard);
    m_modelDrop->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    modelRow->addWidget(m_modelDrop, 1);

    m_refreshBtn = new PaperButton(QStringLiteral("Refresh"), false, topCard);
    m_clearBtn = new PaperButton(QStringLiteral("New chat"), false, topCard);
    modelRow->addWidget(m_refreshBtn);
    modelRow->addWidget(m_clearBtn);
    topCol->addLayout(modelRow);

    auto *ctxRow = new QHBoxLayout;
    ctxRow->setSpacing(8);
    auto *deskPill = new TogglePill(QStringLiteral("Desktop"), m_includeDesktop, topCard);
    auto *codePill = new TogglePill(QStringLiteral("Codebase"), m_includeCodebase, topCard);
    auto *autoPill = new TogglePill(QStringLiteral("Auto-apply"), m_autoApply, topCard);
    m_desktopToggle = deskPill;
    m_codebaseToggle = codePill;
    m_autoApplyToggle = autoPill;
    ctxRow->addWidget(m_desktopToggle);
    ctxRow->addWidget(m_codebaseToggle);
    ctxRow->addWidget(m_autoApplyToggle);
    ctxRow->addSpacing(6);
    m_contextLabel = new Ink(QStringLiteral("Scanning live desktop context…"), 12, QFont::Normal, Ink::Faint, topCard);
    m_contextLabel->setWordWrap(true);
    ctxRow->addWidget(m_contextLabel, 1);
    topCol->addLayout(ctxRow);

    root->addWidget(topCard);

    // Conversation feed.
    m_feedHost = new QWidget(this);
    m_feedLayout = new QVBoxLayout(m_feedHost);
    m_feedLayout->setContentsMargins(0, 0, 0, 0);
    m_feedLayout->setSpacing(10);
    root->addWidget(m_feedHost);

    // Composer card.
    auto *composer = new Card(this);
    auto *compCol = new QVBoxLayout(composer);
    compCol->setContentsMargins(16, 14, 16, 14);
    compCol->setSpacing(10);

    m_input = new QPlainTextEdit(composer);
    m_input->setPlaceholderText(QStringLiteral(
        "Prompt Origami Dev AI… (Enter sends, Shift+Enter newline)"));
    m_input->setFixedHeight(88);
    m_input->installEventFilter(this);
    compCol->addWidget(m_input);

    auto *compBottom = new QHBoxLayout;
    compBottom->setSpacing(8);
    m_status = new Ink({}, 12, QFont::Normal, Ink::Soft, composer);
    compBottom->addWidget(m_status, 1);
    m_ghAuthBtn = new PaperButton(QStringLiteral("Sign in GitHub"), false, composer);
    m_pushMainBtn = new PaperButton(QStringLiteral("Push to main"), false, composer);
    m_stopBtn = new PaperButton(QStringLiteral("Stop"), false, composer);
    m_stopBtn->setVisible(false);
    m_sendBtn = new PaperButton(QStringLiteral("Send prompt"), true, composer);
    compBottom->addWidget(m_ghAuthBtn);
    compBottom->addWidget(m_pushMainBtn);
    compBottom->addWidget(m_stopBtn);
    compBottom->addWidget(m_sendBtn);
    compCol->addLayout(compBottom);

    root->addWidget(composer);

    // Wiring.
    connect(m_providerDrop, &PaperDropdown::picked, this, [this](const QString &p) {
        m_providerFilter = p;
        rebuildModels();
    });
    connect(m_modelDrop, &PaperDropdown::picked, this, [this](const QString &id) {
        m_selectedModelId = id;
        updateStatus();
    });
    connect(m_refreshBtn, &PaperButton::clicked, this, [this] {
        startModelRefresh();
        m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
        m_client->refreshGithubStatus();
    });
    connect(m_clearBtn, &PaperButton::clicked, this, &AiPrompterPage::clearChat);

    connect(deskPill, &PaperButton::clicked, this, [this, deskPill] {
        m_includeDesktop = !m_includeDesktop;
        deskPill->setOn(m_includeDesktop);
        m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
    });
    connect(codePill, &PaperButton::clicked, this, [this, codePill] {
        m_includeCodebase = !m_includeCodebase;
        codePill->setOn(m_includeCodebase);
        m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
    });
    connect(autoPill, &PaperButton::clicked, this, [this, autoPill] {
        m_autoApply = !m_autoApply;
        autoPill->setOn(m_autoApply);
    });

    connect(m_ghAuthBtn, &PaperButton::clicked, this, [this] {
        const auto &gh = m_client->githubStatus();
        if (gh.loggedIn && !m_ghLoggingIn) {
            QMenu menu(this);
            QAction *reauth = menu.addAction(QStringLiteral("Sign in / switch account in browser…"));
            QAction *signOut = menu.addAction(QStringLiteral("Sign out (@%1)").arg(gh.account));
            connect(reauth, &QAction::triggered, this, &AiPrompterPage::startGithubSignIn);
            connect(signOut, &QAction::triggered, this, [this] {
                m_client->logoutGithub();
                emit said(QStringLiteral("Signed out of GitHub."), false);
            });
            menu.exec(m_ghAuthBtn->mapToGlobal(QPoint(0, m_ghAuthBtn->height())));
        } else {
            startGithubSignIn();
        }
    });
    connect(m_pushMainBtn, &PaperButton::clicked, this, &AiPrompterPage::pushToMain);

    connect(m_sendBtn, &PaperButton::clicked, this, [this] {
        const QString text = m_input->toPlainText().trimmed();
        if (!text.isEmpty() && sendText(text))
            m_input->clear();
    });
    connect(m_stopBtn, &PaperButton::clicked, this, &AiPrompterPage::stopActive);

    connect(m_client, &OrigamiClient::aiModelsChanged, this, [this] {
        m_loadingModels = false;
        rebuildModels();
    });
    connect(m_client, &OrigamiClient::statusChanged, this, [this] {
        if (isVisible() && m_client->status() == OrigamiClient::Status::Ready) {
            if (m_client->aiModels().isEmpty() && !m_loadingModels)
                startModelRefresh();
            if (m_client->aiContext().summary.isEmpty())
                m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
            m_client->refreshGithubStatus();
        }
    });
    connect(m_client, &OrigamiClient::githubStatusChanged, this, &AiPrompterPage::updateGithubControls);
    connect(m_client, &OrigamiClient::githubAuthCode, this, [this](const QString &code, const QString &url) {
        m_ghAuthCode = code;
        if (auto *cb = QGuiApplication::clipboard())
            cb->setText(code);
        if (!m_client->isDemo() && !url.isEmpty())
            QDesktopServices::openUrl(QUrl(url));
        updateStatus();
        emit said(QStringLiteral("GitHub code %1 copied — finish sign-in in your browser.").arg(code), false);
    });
    connect(m_client, &OrigamiClient::githubAuthFinished, this, [this](bool ok, const QString &account, const QString &error) {
        m_ghLoggingIn = false;
        m_ghAuthCode.clear();
        updateGithubControls();
        updateStatus();
        if (ok) {
            emit said(QStringLiteral("Signed in to GitHub as @%1.").arg(account), false);
            if (m_pushAfterAuth) {
                m_pushAfterAuth = false;
                pushToMain();
            }
        } else {
            m_pushAfterAuth = false;
            emit said(error.isEmpty() ? QStringLiteral("GitHub sign-in failed.") : error, true);
        }
    });
    connect(m_client, &OrigamiClient::githubPushProgress, this, [this](const QString &line) {
        const QString cleaned = line.simplified();
        if (cleaned.isEmpty())
            return;
        m_pushProgress = cleaned;
        updateStatus();
    });
    connect(m_client, &OrigamiClient::githubPushFinished, this, [this](bool ok, const QString &, const QString &summary, const QString &error) {
        m_pushingMain = false;
        m_pushProgress.clear();
        updateGithubControls();
        updateStatus();
        m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
        emit said(ok ? summary : (error.isEmpty() ? QStringLiteral("Push to main failed.") : error), !ok);
    });
    connect(m_client, &OrigamiClient::aiContextChanged, this, [this] {
        const auto &c = m_client->aiContext();
        m_contextLabel->setText(c.summary.isEmpty() ? QStringLiteral("Context ready") : c.summary);
    });
    connect(m_client, &OrigamiClient::aiPromptProgress, this, [this](const QString &requestId, const QString &line) {
        if (m_activeRequestId.isEmpty() || requestId != m_activeRequestId)
            return;
        const QString cleaned = line.simplified();
        if (cleaned.isEmpty())
            return;
        m_activeProgress = cleaned;
        if (m_pendingProgress)
            m_pendingProgress->setText(m_activeProgress);
    });
    connect(m_client, &OrigamiClient::aiPromptFinished, this, [this](const OrigamiClient::AiReply &r) {
        if (!m_activeRequestId.isEmpty() && r.requestId != m_activeRequestId)
            return;
        m_activeRequestId.clear();
        m_activeProgress.clear();

        ChatMessage msg;
        msg.role = QStringLiteral("assistant");
        msg.provider = r.provider;
        msg.model = r.model;
        msg.modelLabel = r.model;
        for (const auto &m : m_client->aiModels()) {
            if (m.provider == r.provider && m.model == r.model) {
                msg.modelLabel = m.label;
                break;
            }
        }
        msg.elapsedMs = r.elapsedMs;
        msg.contextSummary = r.contextSummary;
        msg.error = !r.ok;
        msg.content = r.ok ? r.reply : (r.error.isEmpty() ? QStringLiteral("Prompt failed.") : r.error);
        msg.actions = r.actions;
        m_messages.append(msg);
        const int idx = int(m_messages.size()) - 1;
        saveSession();
        rebuildMessages();
        updateStatus();

        if (!r.ok) {
            emit said(msg.content, true);
        } else {
            if (m_autoApply && !r.actions.isEmpty())
                applyActionsAt(idx);
            if (r.devRebuildReady) {
                m_relaunching = true;
                updateStatus();
                emit said(QStringLiteral("Updating & relaunching Origami Dev…"), false);
                m_client->applyDevUpdate(QCoreApplication::applicationPid(), QStringLiteral("ai"),
                                         [this](bool ok, const QString &err) {
                                             if (ok) {
                                                 if (!m_client->isDemo())
                                                     QCoreApplication::quit();
                                             } else {
                                                 m_relaunching = false;
                                                 updateStatus();
                                                 emit said(err.isEmpty() ? QStringLiteral("Auto-update relaunch failed.") : err, true);
                                             }
                                         });
            } else if (!r.devRebuildNote.isEmpty()) {
                emit said(r.devRebuildNote, true);
            }
        }
    });

    connect(&Style::get(), &Style::changed, this, &AiPrompterPage::restyleComposer);
    restyleComposer();
    loadSession();
    rebuildModels();
    rebuildMessages();
    updateGithubControls();
    updateStatus();
}

void AiPrompterPage::startModelRefresh() {
    m_loadingModels = true;
    rebuildModels();
    m_client->refreshAiModels();
}

void AiPrompterPage::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    if (m_client->aiModels().isEmpty() && !m_loadingModels)
        startModelRefresh();
    if (!m_loaded || m_client->aiContext().summary.isEmpty()) {
        m_loaded = true;
        m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
    }
    m_client->refreshGithubStatus();
}

bool AiPrompterPage::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_input && event->type() == QEvent::ShortcutOverride && !m_input->isReadOnly()) {
        auto *ke = static_cast<QKeyEvent *>(event);
        const auto mods = ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
        const bool plainTextKey = mods == Qt::NoModifier && !ke->text().isEmpty() && ke->key() != Qt::Key_Escape;
        const bool editingShortcut = ke->matches(QKeySequence::Undo) || ke->matches(QKeySequence::Redo)
                                     || ke->matches(QKeySequence::Cut) || ke->matches(QKeySequence::Copy)
                                     || ke->matches(QKeySequence::Paste) || ke->matches(QKeySequence::SelectAll);
        if (plainTextKey || editingShortcut || ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter
            || ke->key() == Qt::Key_Backspace || ke->key() == Qt::Key_Delete) {
            event->accept();
            return true;
        }
    }
    if (watched == m_input && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if ((ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter)
            && !(ke->modifiers() & Qt::ShiftModifier)) {
            if (m_activeRequestId.isEmpty()) {
                const QString text = m_input->toPlainText().trimmed();
                if (!text.isEmpty() && sendText(text))
                    m_input->clear();
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void AiPrompterPage::restyleComposer() {
    const Style &st = Style::get();
    m_input->setStyleSheet(QStringLiteral(
        "QPlainTextEdit { background: %1; color: %2; border: 1px solid %3; border-radius: %4px;"
        " padding: 10px 12px; font-size: 13px; }"
        "QPlainTextEdit:focus { border-color: %5; }")
                               .arg(st.paperHi().name(), st.ink().name(), st.line().name(),
                                    QString::number(int(st.smallRadius())), st.accent().name()));
}

const AiModel *AiPrompterPage::currentModel() const {
    for (const auto &m : m_client->aiModels())
        if (m.id == m_selectedModelId)
            return &m;
    return nullptr;
}

void AiPrompterPage::selectModel(const QString &modelId) {
    m_selectedModelId = modelId;
    m_modelDrop->setCurrent(modelId);
    updateStatus();
}

void AiPrompterPage::rebuildModels() {
    QList<PaperDropdown::Item> items;
    QString firstId;
    bool stillPresent = false;
    for (const auto &m : m_client->aiModels()) {
        if (m_providerFilter != "all" && m.provider != m_providerFilter)
            continue;
        if (firstId.isEmpty())
            firstId = m.id;
        if (m.id == m_selectedModelId)
            stillPresent = true;
        items.append({m.id, m.label, m.detail});
    }
    if (items.isEmpty()) {
        const QString emptyLabel = m_loadingModels
            ? QStringLiteral("Scanning installed models…")
            : QStringLiteral("No models found — click Refresh");
        items.append(PaperDropdown::Item{QString(), emptyLabel, {}});
        m_modelDrop->setItems(items);
        m_modelDrop->setCurrent({});
        m_selectedModelId.clear();
    } else {
        m_modelDrop->setItems(items);
        if (!stillPresent)
            m_selectedModelId = firstId;
        m_modelDrop->setCurrent(m_selectedModelId);
    }
    updateStatus();
}

bool AiPrompterPage::sendText(const QString &text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || !m_activeRequestId.isEmpty())
        return false;
    const AiModel *m = currentModel();
    if (!m) {
        emit said(m_loadingModels
                      ? QStringLiteral("Still scanning installed models — try again in a moment.")
                      : QStringLiteral("Pick a model first (or click Refresh to discover installed models)."),
                  true);
        return false;
    }

    QList<OrigamiClient::AiTurn> history;
    for (const auto &msg : m_messages) {
        if (!msg.error)
            history.append({msg.role, msg.content});
    }

    ChatMessage userMsg;
    userMsg.role = QStringLiteral("user");
    userMsg.content = trimmed;
    userMsg.provider = m->provider;
    userMsg.model = m->model;
    userMsg.modelLabel = m->label;
    m_messages.append(userMsg);

    m_activeRequestId = QStringLiteral("req-%1-%2")
                            .arg(++m_reqCounter)
                            .arg(QUuid::createUuid().toString(QUuid::Id128).left(8));
    m_activeProgress = QStringLiteral("Starting agent…");
    saveSession();
    rebuildMessages();
    updateStatus();

    m_client->sendAiPrompt(m_activeRequestId, m->provider, m->model, trimmed, history,
                           m_includeDesktop, m_includeCodebase);
    return true;
}

void AiPrompterPage::stopActive() {
    if (m_activeRequestId.isEmpty())
        return;
    const QString id = m_activeRequestId;
    m_activeRequestId.clear();
    m_activeProgress.clear();
    m_client->cancelAiPrompt(id);
    rebuildMessages();
    updateStatus();
    emit said(QStringLiteral("Stopped AI prompt."), false);
}

void AiPrompterPage::clearChat() {
    if (!m_activeRequestId.isEmpty())
        stopActive();
    m_messages.clear();
    clearSavedSession();
    rebuildMessages();
    updateStatus();
}

QString AiPrompterPage::sessionFilePath() const {
    const QString state = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation);
    return state + QStringLiteral("/origami/dev-ai-chat.json");
}

void AiPrompterPage::saveSession() const {
    if (m_client->isDemo())
        return;
    const QString path = sessionFilePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonArray arr;
    for (const auto &msg : m_messages) {
        QJsonObject o;
        o["role"] = msg.role;
        o["content"] = msg.content;
        o["provider"] = msg.provider;
        o["model"] = msg.model;
        o["model_label"] = msg.modelLabel;
        o["context_summary"] = msg.contextSummary;
        o["elapsed_ms"] = msg.elapsedMs;
        o["error"] = msg.error;
        o["actions_applied"] = msg.actionsApplied;
        o["action_result"] = msg.actionResult;
        QJsonArray acts;
        for (const auto &a : msg.actions) {
            QJsonObject ao;
            ao["kind"] = a.kind;
            ao["label"] = a.label;
            ao["raw_json"] = a.rawJson;
            acts.append(ao);
        }
        o["actions"] = acts;
        arr.append(o);
    }
    QJsonObject root;
    root["selected_model"] = m_selectedModelId;
    root["messages"] = arr;

    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void AiPrompterPage::loadSession() {
    if (m_client->isDemo())
        return;
    QFile file(sessionFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QString savedModel = root.value("selected_model").toString();
    if (!savedModel.isEmpty())
        m_selectedModelId = savedModel;
    for (const QJsonValue &v : root.value("messages").toArray()) {
        const QJsonObject o = v.toObject();
        ChatMessage msg;
        msg.role = o.value("role").toString();
        msg.content = o.value("content").toString();
        msg.provider = o.value("provider").toString();
        msg.model = o.value("model").toString();
        msg.modelLabel = o.value("model_label").toString();
        msg.contextSummary = o.value("context_summary").toString();
        msg.elapsedMs = o.value("elapsed_ms").toInteger();
        msg.error = o.value("error").toBool();
        msg.actionsApplied = o.value("actions_applied").toBool();
        msg.actionResult = o.value("action_result").toString();
        for (const QJsonValue &av : o.value("actions").toArray()) {
            const QJsonObject ao = av.toObject();
            AiAction a;
            a.kind = ao.value("kind").toString();
            a.label = ao.value("label").toString();
            a.rawJson = ao.value("raw_json").toString();
            msg.actions.append(a);
        }
        if (!msg.role.isEmpty() && !msg.content.isEmpty())
            m_messages.append(msg);
    }
}

void AiPrompterPage::clearSavedSession() const {
    if (m_client->isDemo())
        return;
    QFile::remove(sessionFilePath());
}

int AiPrompterPage::lastActionsCount() const {
    if (m_messages.isEmpty())
        return 0;
    return int(m_messages.last().actions.size());
}

void AiPrompterPage::applyActionsAt(int messageIndex) {
    if (messageIndex < 0 || messageIndex >= m_messages.size())
        return;
    const auto actions = m_messages[messageIndex].actions;
    if (actions.isEmpty())
        return;
    m_client->applyAiActions(actions, [this, messageIndex](bool ok, const QString &summary, bool reload) {
        if (messageIndex >= 0 && messageIndex < m_messages.size()) {
            m_messages[messageIndex].actionsApplied = ok;
            m_messages[messageIndex].actionResult = summary;
            saveSession();
            rebuildMessages();
        }
        if (reload)
            emit settingsReloadNeeded();
        m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
        emit said(summary, !ok);
    });
}

void AiPrompterPage::startGithubSignIn() {
    if (m_ghLoggingIn)
        return;
    m_ghLoggingIn = true;
    m_ghAuthCode.clear();
    updateGithubControls();
    updateStatus();
    m_client->startGithubLogin();
}

void AiPrompterPage::pushToMain() {
    if (m_pushingMain || m_relaunching)
        return;
    if (!m_client->githubStatus().loggedIn) {
        m_pushAfterAuth = true;
        startGithubSignIn();
        return;
    }
    QString commitHint;
    for (int i = int(m_messages.size()) - 1; i >= 0; --i) {
        if (m_messages[i].role == QLatin1String("user") && !m_messages[i].content.trimmed().isEmpty()) {
            commitHint = m_messages[i].content.trimmed();
            break;
        }
    }
    m_pushingMain = true;
    m_pushProgress = QStringLiteral("Preparing push to origin/main…");
    updateGithubControls();
    updateStatus();
    m_client->pushOrigamiMain(commitHint);
}

QString AiPrompterPage::githubButtonText() const {
    return m_ghBtnText;
}

void AiPrompterPage::updateGithubControls() {
    const auto &gh = m_client->githubStatus();
    if (m_ghLoggingIn) {
        m_ghBtnText = QStringLiteral("Signing in…");
        m_ghAuthBtn->setText(m_ghBtnText);
        m_ghAuthBtn->setEnabled(false);
        m_ghAuthBtn->setToolTip(QStringLiteral("Waiting for GitHub browser sign-in…"));
    } else if (gh.loggedIn) {
        const QString acct = gh.account.isEmpty() ? QStringLiteral("GitHub") : QStringLiteral("@%1").arg(gh.account);
        m_ghBtnText = QStringLiteral("GH: %1").arg(acct);
        m_ghAuthBtn->setText(m_ghBtnText);
        m_ghAuthBtn->setEnabled(true);
        m_ghAuthBtn->setToolTip(QStringLiteral("Signed in to GitHub as %1 — click to switch account or sign out").arg(acct));
    } else {
        m_ghBtnText = QStringLiteral("Sign in GitHub");
        m_ghAuthBtn->setText(m_ghBtnText);
        m_ghAuthBtn->setEnabled(true);
        m_ghAuthBtn->setToolTip(QStringLiteral("Sign in to GitHub through your browser"));
    }

    const bool busy = !m_activeRequestId.isEmpty() || m_relaunching;
    if (m_pushingMain) {
        m_pushMainBtn->setText(QStringLiteral("Pushing…"));
        m_pushMainBtn->setEnabled(false);
    } else {
        m_pushMainBtn->setText(QStringLiteral("Push to main"));
        m_pushMainBtn->setEnabled(!busy && !m_ghLoggingIn);
    }
    m_pushMainBtn->setToolTip(
        gh.loggedIn
            ? QStringLiteral("Commit, merge into main, and push to ShaddickDev/Origami on GitHub")
            : QStringLiteral("Sign in to GitHub in your browser, then push updates to origin/main"));
}

void AiPrompterPage::updateStatus() {
    const bool busy = !m_activeRequestId.isEmpty();
    const AiModel *m = currentModel();
    if (m_relaunching) {
        m_status->setText(QStringLiteral("Installing & relaunching Origami Dev…"));
    } else if (m_ghLoggingIn) {
        m_status->setText(
            m_ghAuthCode.isEmpty()
                ? QStringLiteral("Opening GitHub sign-in in browser…")
                : QStringLiteral("GitHub code: %1 (copied) — finish in browser").arg(m_ghAuthCode));
    } else if (m_pushingMain) {
        m_status->setText(m_pushProgress.isEmpty() ? QStringLiteral("Pushing to origin/main…") : m_pushProgress);
    } else if (busy) {
        m_status->setText(QStringLiteral("Thinking with %1…")
                              .arg(m ? m->label : QStringLiteral("AI")));
    } else if (m) {
        m_status->setText(QStringLiteral("Ready · %1 (%2)").arg(m->label, providerTitle(m->provider)));
    } else if (m_loadingModels) {
        m_status->setText(QStringLiteral("Scanning installed models…"));
    } else {
        m_status->setText(QStringLiteral("No AI model selected"));
    }
    m_sendBtn->setVisible(!busy);
    m_sendBtn->setEnabled(!busy && !m_relaunching && m != nullptr);
    m_stopBtn->setVisible(busy);
    m_input->setReadOnly(busy || m_relaunching);
    updateGithubControls();
}

void AiPrompterPage::rebuildMessages() {
    m_pendingProgress = nullptr;
    while (QLayoutItem *it = m_feedLayout->takeAt(0)) {
        delete it->widget();
        delete it;
    }

    if (m_messages.isEmpty()) {
        auto *welcome = new Card(m_feedHost);
        auto *wc = new QVBoxLayout(welcome);
        wc->setContentsMargins(20, 18, 20, 18);
        wc->setSpacing(10);
        wc->addWidget(new Ink(QStringLiteral("Context-Aware Origami Dev Prompter"), 15, QFont::DemiBold, Ink::Strong, welcome));
        auto *sub = new Ink(QStringLiteral(
            "Every prompt automatically sees your live theme, Origami settings, enabled modules, "
            "monitors, open windows, installed apps, and Origami git repo. Pick any installed model above "
            "or try a quick starter:"),
            13, QFont::Normal, Ink::Soft, welcome);
        sub->setWordWrap(true);
        wc->addWidget(sub);

        const QStringList starters = {
            QStringLiteral("Audit my active theme, bar, and window setup and suggest improvements"),
            QStringLiteral("Switch Frames to Windows-like Floating first with 12px gaps"),
            QStringLiteral("Summarize my monitors, open windows, and installed apps right now"),
            QStringLiteral("Explain how Origami's Island bar renders its curves and handles hover"),
        };
        for (const QString &s : starters) {
            auto *btn = new PaperButton(s, false, welcome);
            connect(btn, &PaperButton::clicked, this, [this, s] { sendText(s); });
            wc->addWidget(btn);
        }
        m_feedLayout->addWidget(welcome);
        return;
    }

    for (int i = 0; i < m_messages.size(); ++i) {
        const ChatMessage &msg = m_messages[i];
        auto *card = new Card(m_feedHost);
        auto *col = new QVBoxLayout(card);
        col->setContentsMargins(16, 12, 16, 12);
        col->setSpacing(8);

        auto *hdr = new QHBoxLayout;
        hdr->setSpacing(8);
        const bool isUser = msg.role == "user";
        const QString who = isUser
            ? QStringLiteral("You")
            : QStringLiteral("%1 · %2").arg(msg.modelLabel, providerTitle(msg.provider));
        hdr->addWidget(new Ink(who, 12, QFont::DemiBold, isUser ? Ink::Soft : Ink::Strong, card));
        if (!isUser && msg.elapsedMs > 0) {
            const QString secs = QString::number(msg.elapsedMs / 1000.0, 'f', 1) + QStringLiteral("s");
            hdr->addWidget(new Ink(secs, 11, QFont::Normal, Ink::Faint, card));
        }
        hdr->addStretch(1);
        if (!isUser) {
            auto *copyBtn = new PaperButton(QStringLiteral("Copy"), false, card);
            const QString textToCopy = msg.content;
            connect(copyBtn, &PaperButton::clicked, this, [this, textToCopy] {
                if (auto *cb = QGuiApplication::clipboard())
                    cb->setText(textToCopy);
                emit said(QStringLiteral("Copied response to clipboard."), false);
            });
            hdr->addWidget(copyBtn);
        }
        col->addLayout(hdr);

        auto *body = new Ink(msg.content, 13, QFont::Normal, msg.error ? Ink::Strong : Ink::Soft, card);
        body->setWordWrap(true);
        body->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        col->addWidget(body);

        if (!msg.actions.isEmpty()) {
            auto *actBox = new Card(card);
            auto *ac = new QVBoxLayout(actBox);
            ac->setContentsMargins(12, 10, 12, 10);
            ac->setSpacing(6);
            ac->addWidget(new Ink(QStringLiteral("Proposed Origami actions (%1)").arg(msg.actions.size()),
                                  12, QFont::DemiBold, Ink::Strong, actBox));
            for (const AiAction &a : msg.actions) {
                const QString line = QStringLiteral("• [%1] %2")
                    .arg(a.kind, a.label.isEmpty() ? a.rawJson : a.label);
                auto *al = new Ink(line, 12, QFont::Normal, Ink::Soft, actBox);
                al->setWordWrap(true);
                ac->addWidget(al);
            }
            auto *actRow = new QHBoxLayout;
            actRow->setSpacing(8);
            if (!msg.actionResult.isEmpty()) {
                auto *res = new Ink(msg.actionResult, 12, QFont::DemiBold, Ink::Soft, actBox);
                res->setWordWrap(true);
                actRow->addWidget(res, 1);
            } else {
                actRow->addStretch(1);
            }
            if (!msg.actionsApplied) {
                auto *applyBtn = new PaperButton(QStringLiteral("Apply actions"), true, actBox);
                connect(applyBtn, &PaperButton::clicked, this, [this, i] { applyActionsAt(i); });
                actRow->addWidget(applyBtn);
            }
            ac->addLayout(actRow);
            col->addWidget(actBox);
        }

        m_feedLayout->addWidget(card);
    }

    if (!m_activeRequestId.isEmpty()) {
        auto *pending = new Card(m_feedHost);
        auto *pc = new QVBoxLayout(pending);
        pc->setContentsMargins(16, 12, 16, 12);
        pc->setSpacing(4);
        const AiModel *m = currentModel();
        pc->addWidget(new Ink(QStringLiteral("Waiting for %1…")
                                  .arg(m ? m->label : QStringLiteral("model")),
                              13, QFont::DemiBold, Ink::Soft, pending));
        m_pendingProgress = new ProgressLine(
            m_activeProgress.isEmpty() ? QStringLiteral("Starting agent…") : m_activeProgress,
            pending);
        pc->addWidget(m_pendingProgress);
        m_feedLayout->addWidget(pending);
    }
}
