#include "aiprompterpage.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QShowEvent>
#include <QUuid>
#include <QVBoxLayout>

#include "chrome.h"
#include "displaymanager.h"
#include "prismmark.h"
#include "style.h"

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
    compBottom->setSpacing(10);
    m_status = new Ink({}, 12, QFont::Normal, Ink::Soft, composer);
    compBottom->addWidget(m_status, 1);
    m_stopBtn = new PaperButton(QStringLiteral("Stop"), false, composer);
    m_stopBtn->setVisible(false);
    m_sendBtn = new PaperButton(QStringLiteral("Send prompt"), true, composer);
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
        m_client->refreshAiModels();
        m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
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

    connect(m_sendBtn, &PaperButton::clicked, this, [this] {
        const QString text = m_input->toPlainText().trimmed();
        if (!text.isEmpty()) {
            m_input->clear();
            sendText(text);
        }
    });
    connect(m_stopBtn, &PaperButton::clicked, this, &AiPrompterPage::stopActive);

    connect(m_client, &OrigamiClient::aiModelsChanged, this, &AiPrompterPage::rebuildModels);
    connect(m_client, &OrigamiClient::aiContextChanged, this, [this] {
        const auto &c = m_client->aiContext();
        m_contextLabel->setText(c.summary.isEmpty() ? QStringLiteral("Context ready") : c.summary);
    });
    connect(m_client, &OrigamiClient::aiPromptFinished, this, [this](const OrigamiClient::AiReply &r) {
        if (!m_activeRequestId.isEmpty() && r.requestId != m_activeRequestId)
            return;
        m_activeRequestId.clear();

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
        rebuildMessages();
        updateStatus();

        if (!r.ok) {
            emit said(msg.content, true);
        } else if (m_autoApply && !r.actions.isEmpty()) {
            applyActionsAt(idx);
        }
    });

    connect(&Style::get(), &Style::changed, this, &AiPrompterPage::restyleComposer);
    restyleComposer();
    rebuildModels();
    rebuildMessages();
    updateStatus();
}

void AiPrompterPage::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    if (!m_loaded) {
        m_loaded = true;
        if (m_client->aiModels().isEmpty())
            m_client->refreshAiModels();
        m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
    }
}

bool AiPrompterPage::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_input && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if ((ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter)
            && !(ke->modifiers() & Qt::ShiftModifier)) {
            if (m_activeRequestId.isEmpty()) {
                const QString text = m_input->toPlainText().trimmed();
                if (!text.isEmpty()) {
                    m_input->clear();
                    sendText(text);
                }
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
        items.append(PaperDropdown::Item{QString(), QStringLiteral("No models found — click Refresh"), {}});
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

void AiPrompterPage::sendText(const QString &text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty() || !m_activeRequestId.isEmpty())
        return;
    const AiModel *m = currentModel();
    if (!m) {
        emit said(QStringLiteral("Pick a model first (or click Refresh to discover installed models)."), true);
        return;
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
    rebuildMessages();
    updateStatus();

    m_client->sendAiPrompt(m_activeRequestId, m->provider, m->model, trimmed, history,
                           m_includeDesktop, m_includeCodebase);
}

void AiPrompterPage::stopActive() {
    if (m_activeRequestId.isEmpty())
        return;
    const QString id = m_activeRequestId;
    m_activeRequestId.clear();
    m_client->cancelAiPrompt(id);
    updateStatus();
    emit said(QStringLiteral("Stopped AI prompt."), false);
}

void AiPrompterPage::clearChat() {
    if (!m_activeRequestId.isEmpty())
        stopActive();
    m_messages.clear();
    rebuildMessages();
    updateStatus();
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
            rebuildMessages();
        }
        if (reload)
            emit settingsReloadNeeded();
        m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
        emit said(summary, !ok);
    });
}

void AiPrompterPage::updateStatus() {
    const bool busy = !m_activeRequestId.isEmpty();
    const AiModel *m = currentModel();
    if (busy) {
        m_status->setText(QStringLiteral("Thinking with %1…")
                              .arg(m ? m->label : QStringLiteral("AI")));
    } else if (m) {
        m_status->setText(QStringLiteral("Ready · %1 (%2)").arg(m->label, providerTitle(m->provider)));
    } else {
        m_status->setText(QStringLiteral("No AI model selected"));
    }
    m_sendBtn->setVisible(!busy);
    m_sendBtn->setEnabled(!busy && m != nullptr);
    m_stopBtn->setVisible(busy);
    m_input->setReadOnly(busy);
}

void AiPrompterPage::rebuildMessages() {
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
        auto *pc = new QHBoxLayout(pending);
        pc->setContentsMargins(16, 12, 16, 12);
        const AiModel *m = currentModel();
        pc->addWidget(new Ink(QStringLiteral("Waiting for %1…")
                                  .arg(m ? m->label : QStringLiteral("model")),
                              13, QFont::Normal, Ink::Faint, pending));
        m_feedLayout->addWidget(pending);
    }
}
