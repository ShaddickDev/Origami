#include "aiprompterpage.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QShowEvent>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>
#include <functional>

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
        setAccent(on);
        syncText();
    }

private:
    void syncText() {
        setText(QStringLiteral("%1: %2").arg(m_label, m_on ? QStringLiteral("ON") : QStringLiteral("OFF")));
    }
    QString m_label;
    bool m_on = false;
};

constexpr int kMaxPendingImages = 6;

bool isImageFilePath(const QString &path) {
    static const QStringList exts = {
        QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
        QStringLiteral("webp"), QStringLiteral("bmp"), QStringLiteral("gif"),
        QStringLiteral("tif"), QStringLiteral("tiff"),
    };
    const QString suffix = QFileInfo(path).suffix().toLower();
    return exts.contains(suffix);
}

QList<QImage> extractImagesFromMime(const QMimeData *source) {
    QList<QImage> out;
    if (!source)
        return out;

    if (source->hasImage()) {
        QImage img = qvariant_cast<QImage>(source->imageData());
        if (img.isNull()) {
            const QPixmap pm = qvariant_cast<QPixmap>(source->imageData());
            if (!pm.isNull())
                img = pm.toImage();
        }
        if (!img.isNull()) {
            out.append(img);
            return out;
        }
    }

    // Wayland/X11 screenshot tools often advertise raw image/png or image/webp bytes
    // without populating Qt's decoded imageData variant.
    static const QStringList preferred = {
        QStringLiteral("image/png"),
        QStringLiteral("image/jpeg"),
        QStringLiteral("image/webp"),
        QStringLiteral("image/bmp"),
        QStringLiteral("image/gif"),
    };
    const QStringList formats = source->formats();
    for (const QString &fmt : preferred) {
        if (formats.contains(fmt)) {
            QImage img;
            if (img.loadFromData(source->data(fmt)) && !img.isNull()) {
                out.append(img);
                return out;
            }
        }
    }
    for (const QString &fmt : formats) {
        if (!fmt.startsWith(QLatin1String("image/")) || preferred.contains(fmt))
            continue;
        QImage img;
        if (img.loadFromData(source->data(fmt)) && !img.isNull()) {
            out.append(img);
            return out;
        }
    }

    // Copied or dropped local image file URLs (e.g. from a file manager or screenshot tool).
    if (source->hasUrls()) {
        QList<QUrl> urls = source->urls();
        bool allLocalImages = !urls.isEmpty();
        QStringList localPaths;
        for (const QUrl &u : urls) {
            if (!u.isLocalFile()) {
                allLocalImages = false;
                break;
            }
            const QString p = u.toLocalFile();
            if (!isImageFilePath(p) || !QFileInfo::exists(p)) {
                allLocalImages = false;
                break;
            }
            localPaths.append(p);
        }
        if (allLocalImages) {
            for (const QString &p : localPaths) {
                QImageReader reader(p);
                reader.setAutoTransform(true);
                const QImage img = reader.read();
                if (!img.isNull())
                    out.append(img);
            }
        }
    }

    return out;
}

bool hasImageMime(const QMimeData *source) {
    if (!source)
        return false;
    if (source->hasImage())
        return true;
    for (const QString &fmt : source->formats()) {
        if (fmt.startsWith(QLatin1String("image/")))
            return true;
    }
    if (source->hasUrls()) {
        const auto urls = source->urls();
        if (!urls.isEmpty()) {
            bool allImages = true;
            for (const QUrl &u : urls) {
                if (!u.isLocalFile() || !isImageFilePath(u.toLocalFile())) {
                    allImages = false;
                    break;
                }
            }
            if (allImages)
                return true;
        }
    }
    return false;
}

// QPlainTextEdit subclass that accepts pasted or dropped screenshots without
// interfering with normal text editing.
class PromptInput : public QPlainTextEdit {
public:
    explicit PromptInput(std::function<void(const QList<QImage> &)> onImages, QWidget *parent = nullptr)
        : QPlainTextEdit(parent), m_onImages(std::move(onImages)) {}

protected:
    bool canInsertFromMimeData(const QMimeData *source) const override {
        if (!isReadOnly() && hasImageMime(source))
            return true;
        return QPlainTextEdit::canInsertFromMimeData(source);
    }

    void insertFromMimeData(const QMimeData *source) override {
        if (isReadOnly())
            return;
        const QList<QImage> images = extractImagesFromMime(source);
        if (!images.isEmpty()) {
            if (m_onImages)
                m_onImages(images);
            return;
        }
        QPlainTextEdit::insertFromMimeData(source);
    }

private:
    std::function<void(const QList<QImage> &)> m_onImages;
};

// Rounded screenshot thumbnail chip used both in the composer attachment strip
// (with a top-right dismiss button) and inside sent user message cards.
class ImageThumbChip : public QWidget {
public:
    ImageThumbChip(const QPixmap &pixmap, const QString &tooltip, QSize size,
                   std::function<void()> onOpen, std::function<void()> onRemove = {},
                   QWidget *parent = nullptr)
        : QWidget(parent),
          m_pixmap(pixmap),
          m_onOpen(std::move(onOpen)),
          m_onRemove(std::move(onRemove)) {
        setFixedSize(size);
        setMouseTracking(true);
        setCursor(Qt::PointingHandCursor);
        setToolTip(tooltip);
        connect(&Style::get(), &Style::changed, this, qOverload<>(&QWidget::update));
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const Style &st = Style::get();
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const qreal rad = st.smallRadius() + 2.0;

        QPainterPath clip;
        clip.addRoundedRect(r, rad, rad);

        p.save();
        p.setClipPath(clip);
        p.fillRect(r, st.paperHi());
        if (!m_pixmap.isNull()) {
            const QSizeF src = m_pixmap.size();
            const qreal scale = qMax(r.width() / src.width(), r.height() / src.height());
            const QSizeF scaled = src * scale;
            const QRectF target(r.center().x() - scaled.width() * 0.5,
                                r.center().y() - scaled.height() * 0.5,
                                scaled.width(), scaled.height());
            p.drawPixmap(target, m_pixmap, QRectF(QPointF(0, 0), src));
        } else {
            p.setPen(st.inkFaint());
            p.setFont(st.font(10, QFont::Normal));
            p.drawText(r, Qt::AlignCenter, QStringLiteral("Image"));
        }
        p.restore();

        p.setPen(QPen(m_hover ? st.accent() : st.line(), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, rad, rad);

        if (m_onRemove) {
            const QRectF closeR = closeRect();
            p.setPen(QPen(m_hoverClose ? st.accent() : st.line(), 1.0));
            p.setBrush(m_hoverClose ? st.accent() : Style::alpha(st.paper(), 0.92));
            p.drawEllipse(closeR);
            p.setPen(QPen(m_hoverClose ? st.onAccent() : st.ink(), 1.5, Qt::SolidLine, Qt::RoundCap));
            const qreal pad = 5.0;
            p.drawLine(QPointF(closeR.left() + pad, closeR.top() + pad),
                       QPointF(closeR.right() - pad, closeR.bottom() - pad));
            p.drawLine(QPointF(closeR.right() - pad, closeR.top() + pad),
                       QPointF(closeR.left() + pad, closeR.bottom() - pad));
        }
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        const bool overClose = m_onRemove && closeRect().contains(event->position());
        if (overClose != m_hoverClose || !m_hover) {
            m_hover = true;
            m_hoverClose = overClose;
            update();
        }
        QWidget::mouseMoveEvent(event);
    }

    void enterEvent(QEnterEvent *event) override {
        m_hover = true;
        update();
        QWidget::enterEvent(event);
    }

    void leaveEvent(QEvent *event) override {
        m_hover = false;
        m_hoverClose = false;
        update();
        QWidget::leaveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && rect().contains(event->pos())) {
            if (m_onRemove && closeRect().contains(event->position())) {
                m_onRemove();
                return;
            }
            if (m_onOpen) {
                m_onOpen();
                return;
            }
        }
        QWidget::mouseReleaseEvent(event);
    }

private:
    QRectF closeRect() const {
        return QRectF(width() - 22.0, 4.0, 18.0, 18.0);
    }

    QPixmap m_pixmap;
    std::function<void()> m_onOpen;
    std::function<void()> m_onRemove;
    bool m_hover = false;
    bool m_hoverClose = false;
};

} // namespace

AiPrompterPage::AiPrompterPage(OrigamiClient *client, QWidget *parent,
                               const QString &sessionFileOverride)
    : QWidget(parent), m_client(client), m_sessionFileOverride(sessionFileOverride) {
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

    m_attachHost = new QWidget(composer);
    m_attachLayout = new QHBoxLayout(m_attachHost);
    m_attachLayout->setContentsMargins(0, 0, 0, 0);
    m_attachLayout->setSpacing(8);
    m_attachHost->setVisible(false);
    compCol->addWidget(m_attachHost);

    m_input = new PromptInput(
        [this](const QList<QImage> &images) {
            int added = 0;
            for (const QImage &img : images) {
                if (attachImage(img))
                    ++added;
            }
            if (added > 0) {
                emit said(added == 1 ? QStringLiteral("Attached screenshot from clipboard.")
                                     : QStringLiteral("Attached %1 screenshots.").arg(added),
                          false);
            }
        },
        composer);
    m_input->setPlaceholderText(QStringLiteral(
        "Prompt Origami Dev AI… (Enter sends, Shift+Enter newline, Ctrl+V pastes screenshots)"));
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
        saveSession();
    });
    connect(m_modelDrop, &PaperDropdown::picked, this, [this](const QString &id) {
        m_selectedModelId = id;
        updateStatus();
        saveSession();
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
        saveSession();
        m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
    });
    connect(codePill, &PaperButton::clicked, this, [this, codePill] {
        m_includeCodebase = !m_includeCodebase;
        codePill->setOn(m_includeCodebase);
        saveSession();
        m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
    });
    connect(autoPill, &PaperButton::clicked, this, [this] {
        setAutoApply(!m_autoApply);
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
        if ((!text.isEmpty() || !m_pendingImages.isEmpty()) && sendText(text))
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
            const bool shouldAutoApply = m_autoApply && !r.actions.isEmpty();
            if (shouldAutoApply && r.devRebuildReady) {
                applyActionsAt(idx, [this] { startDevRelaunch(); });
            } else {
                if (shouldAutoApply)
                    applyActionsAt(idx);
                if (r.devRebuildReady)
                    startDevRelaunch();
                else if (!r.devRebuildNote.isEmpty())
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

void AiPrompterPage::keyPressEvent(QKeyEvent *event) {
    const bool shiftCtrlV = event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)
                            && event->key() == Qt::Key_V;
    if ((event->matches(QKeySequence::Paste) || shiftCtrlV) && !m_input->isReadOnly()) {
        if (pasteFromClipboard()) {
            event->accept();
            return;
        }
    }
    QWidget::keyPressEvent(event);
}

bool AiPrompterPage::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_input && event->type() == QEvent::ShortcutOverride && !m_input->isReadOnly()) {
        auto *ke = static_cast<QKeyEvent *>(event);
        const auto mods = ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
        const bool plainTextKey = mods == Qt::NoModifier && !ke->text().isEmpty() && ke->key() != Qt::Key_Escape;
        const bool shiftCtrlV = ke->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)
                                && ke->key() == Qt::Key_V;
        const bool editingShortcut = ke->matches(QKeySequence::Undo) || ke->matches(QKeySequence::Redo)
                                     || ke->matches(QKeySequence::Cut) || ke->matches(QKeySequence::Copy)
                                     || ke->matches(QKeySequence::Paste) || ke->matches(QKeySequence::SelectAll)
                                     || shiftCtrlV;
        if (plainTextKey || editingShortcut || ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter
            || ke->key() == Qt::Key_Backspace || ke->key() == Qt::Key_Delete) {
            event->accept();
            return true;
        }
    }
    if (watched == m_input && event->type() == QEvent::KeyPress) {
        auto *ke = static_cast<QKeyEvent *>(event);
        const bool shiftCtrlV = ke->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)
                                && ke->key() == Qt::Key_V;
        if (shiftCtrlV && !m_input->isReadOnly()) {
            m_input->paste();
            return true;
        }
        if ((ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter)
            && !(ke->modifiers() & Qt::ShiftModifier)) {
            if (m_activeRequestId.isEmpty()) {
                const QString text = m_input->toPlainText().trimmed();
                if ((!text.isEmpty() || !m_pendingImages.isEmpty()) && sendText(text))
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
    saveSession();
}

void AiPrompterPage::setAutoApply(bool on) {
    if (m_autoApply == on)
        return;
    m_autoApply = on;
    syncTogglePills();
    saveSession();
}

void AiPrompterPage::syncTogglePills() {
    if (auto *desk = static_cast<TogglePill *>(m_desktopToggle))
        desk->setOn(m_includeDesktop);
    if (auto *code = static_cast<TogglePill *>(m_codebaseToggle))
        code->setOn(m_includeCodebase);
    if (auto *autoPill = static_cast<TogglePill *>(m_autoApplyToggle))
        autoPill->setOn(m_autoApply);
    if (m_providerDrop)
        m_providerDrop->setCurrent(m_providerFilter);
}

void AiPrompterPage::startDevRelaunch() {
    m_relaunching = true;
    saveSession();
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

bool AiPrompterPage::pasteFromClipboard() {
    auto *cb = QGuiApplication::clipboard();
    if (!cb || m_input->isReadOnly())
        return false;
    QList<QImage> images = extractImagesFromMime(cb->mimeData());
    if (images.isEmpty()) {
        const QImage direct = cb->image();
        if (!direct.isNull())
            images.append(direct);
    }
    if (images.isEmpty())
        return false;

    int added = 0;
    for (const QImage &img : images) {
        if (attachImage(img))
            ++added;
    }
    if (added > 0) {
        emit said(added == 1 ? QStringLiteral("Attached screenshot from clipboard.")
                             : QStringLiteral("Attached %1 screenshots.").arg(added),
                  false);
    }
    return added > 0;
}

bool AiPrompterPage::attachImage(const QImage &image) {
    if (image.isNull())
        return false;
    if (m_pendingImages.size() >= kMaxPendingImages) {
        emit said(QStringLiteral("You can attach up to %1 screenshots per prompt.").arg(kMaxPendingImages), true);
        return false;
    }

    const QString dirPath = attachmentsDirPath();
    if (!QDir().mkpath(dirPath)) {
        emit said(QStringLiteral("Could not create screenshot attachment directory."), true);
        return false;
    }
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString id = QUuid::createUuid().toString(QUuid::Id128).left(8);
    const QString filePath = dirPath + QStringLiteral("/shot-%1-%2.png").arg(stamp, id);
    if (!image.save(filePath, "PNG")) {
        emit said(QStringLiteral("Could not save pasted screenshot."), true);
        return false;
    }

    PendingImage item;
    item.path = filePath;
    item.width = image.width();
    item.height = image.height();
    item.preview = QPixmap::fromImage(
        image.scaled(176, 120, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
    m_pendingImages.append(item);
    rebuildAttachmentStrip();
    updateStatus();
    return true;
}

void AiPrompterPage::removePendingImage(int index) {
    if (index < 0 || index >= m_pendingImages.size())
        return;
    const QString path = m_pendingImages[index].path;
    m_pendingImages.removeAt(index);
    removeOwnedAttachment(path);
    rebuildAttachmentStrip();
    updateStatus();
}

void AiPrompterPage::clearPendingImages() {
    if (m_pendingImages.isEmpty())
        return;
    const auto old = m_pendingImages;
    m_pendingImages.clear();
    for (const auto &img : old)
        removeOwnedAttachment(img.path);
    rebuildAttachmentStrip();
    updateStatus();
}

QStringList AiPrompterPage::pendingImagePaths() const {
    QStringList out;
    out.reserve(m_pendingImages.size());
    for (const auto &img : m_pendingImages)
        out.append(img.path);
    return out;
}

void AiPrompterPage::rebuildAttachmentStrip() {
    while (QLayoutItem *it = m_attachLayout->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    if (m_pendingImages.isEmpty()) {
        m_attachHost->setVisible(false);
        return;
    }
    for (int i = 0; i < m_pendingImages.size(); ++i) {
        const auto &img = m_pendingImages[i];
        const QString path = img.path;
        const QString tip = QStringLiteral("%1×%2 screenshot — click to open, × to remove")
                                .arg(img.width)
                                .arg(img.height);
        auto *chip = new ImageThumbChip(
            img.preview, tip, QSize(88, 58),
            [this, path] {
                if (!m_client->isDemo() && QFileInfo::exists(path))
                    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
            },
            [this, i] { removePendingImage(i); },
            m_attachHost);
        m_attachLayout->addWidget(chip);
    }
    m_attachLayout->addStretch(1);
    if (m_pendingImages.size() > 1) {
        auto *clearImgs = new PaperButton(QStringLiteral("Clear shots"), false, m_attachHost);
        connect(clearImgs, &PaperButton::clicked, this, &AiPrompterPage::clearPendingImages);
        m_attachLayout->addWidget(clearImgs, 0, Qt::AlignVCenter);
    }
    m_attachHost->setVisible(true);
}

bool AiPrompterPage::sendText(const QString &text) {
    QString trimmed = text.trimmed();
    if ((trimmed.isEmpty() && m_pendingImages.isEmpty()) || !m_activeRequestId.isEmpty())
        return false;
    const AiModel *m = currentModel();
    if (!m) {
        emit said(m_loadingModels
                      ? QStringLiteral("Still scanning installed models — try again in a moment.")
                      : QStringLiteral("Pick a model first (or click Refresh to discover installed models)."),
                  true);
        return false;
    }

    const QStringList images = pendingImagePaths();
    if (trimmed.isEmpty()) {
        trimmed = images.size() == 1
            ? QStringLiteral("Inspect the attached screenshot.")
            : QStringLiteral("Inspect the attached screenshots.");
    }

    QList<OrigamiClient::AiTurn> history;
    for (const auto &msg : m_messages) {
        if (!msg.error)
            history.append({msg.role, msg.content, msg.images});
    }

    ChatMessage userMsg;
    userMsg.role = QStringLiteral("user");
    userMsg.content = trimmed;
    userMsg.images = images;
    userMsg.provider = m->provider;
    userMsg.model = m->model;
    userMsg.modelLabel = m->label;
    m_messages.append(userMsg);
    m_showHistory = false;

    m_pendingImages.clear();
    rebuildAttachmentStrip();

    m_activeRequestId = QStringLiteral("req-%1-%2")
                            .arg(++m_reqCounter)
                            .arg(QUuid::createUuid().toString(QUuid::Id128).left(8));
    m_activeProgress = QStringLiteral("Starting agent…");
    saveSession();
    rebuildMessages();
    updateStatus();

    m_client->sendAiPrompt(m_activeRequestId, m->provider, m->model, trimmed, history,
                           m_includeDesktop, m_includeCodebase, images);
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
    for (const auto &msg : m_messages) {
        for (const QString &img : msg.images)
            removeOwnedAttachment(img);
    }
    clearPendingImages();
    m_messages.clear();
    m_showHistory = false;
    saveSession();
    rebuildMessages();
    updateStatus();
}

QString AiPrompterPage::sessionFilePath() const {
    if (!m_sessionFileOverride.isEmpty())
        return m_sessionFileOverride;
    const QString state = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation);
    return state + QStringLiteral("/origami/dev-ai-chat.json");
}

QString AiPrompterPage::attachmentsDirPath() const {
    if (m_client->isDemo())
        return QDir::tempPath() + QStringLiteral("/origami-dev-ai-demo-attachments");
    const QString state = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation);
    return state + QStringLiteral("/origami/dev-ai-attachments");
}

void AiPrompterPage::removeOwnedAttachment(const QString &path) const {
    if (path.isEmpty())
        return;
    const QString ownedRoot = QDir::cleanPath(attachmentsDirPath()) + QLatin1Char('/');
    const QString cleaned = QDir::cleanPath(path);
    if (cleaned.startsWith(ownedRoot))
        QFile::remove(cleaned);
}

void AiPrompterPage::saveSession() const {
    if (m_client->isDemo() && m_sessionFileOverride.isEmpty())
        return;
    const QString path = sessionFilePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonArray arr;
    for (const auto &msg : m_messages) {
        QJsonObject o;
        o["role"] = msg.role;
        o["content"] = msg.content;
        if (!msg.images.isEmpty())
            o["images"] = QJsonArray::fromStringList(msg.images);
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
    root["provider_filter"] = m_providerFilter;
    root["include_desktop"] = m_includeDesktop;
    root["include_codebase"] = m_includeCodebase;
    root["auto_apply"] = m_autoApply;
    root["messages"] = arr;

    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void AiPrompterPage::loadSession() {
    m_showHistory = false;
    if (m_client->isDemo() && m_sessionFileOverride.isEmpty())
        return;
    QFile file(sessionFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QString savedModel = root.value("selected_model").toString();
    if (!savedModel.isEmpty())
        m_selectedModelId = savedModel;
    const QString savedProvider = root.value("provider_filter").toString();
    if (!savedProvider.isEmpty())
        m_providerFilter = savedProvider;
    if (root.contains("include_desktop"))
        m_includeDesktop = root.value("include_desktop").toBool(true);
    if (root.contains("include_codebase"))
        m_includeCodebase = root.value("include_codebase").toBool(true);
    if (root.contains("auto_apply"))
        m_autoApply = root.value("auto_apply").toBool(false);
    syncTogglePills();
    for (const QJsonValue &v : root.value("messages").toArray()) {
        const QJsonObject o = v.toObject();
        ChatMessage msg;
        msg.role = o.value("role").toString();
        msg.content = o.value("content").toString();
        for (const QJsonValue &iv : o.value("images").toArray()) {
            const QString p = iv.toString();
            if (!p.isEmpty())
                msg.images.append(p);
        }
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
        if (!msg.role.isEmpty() && (!msg.content.isEmpty() || !msg.images.isEmpty()))
            m_messages.append(msg);
    }
}

int AiPrompterPage::lastActionsCount() const {
    if (m_messages.isEmpty())
        return 0;
    return int(m_messages.last().actions.size());
}

void AiPrompterPage::applyActionsAt(int messageIndex, std::function<void()> onDone) {
    if (messageIndex < 0 || messageIndex >= m_messages.size()) {
        if (onDone)
            onDone();
        return;
    }
    const auto actions = m_messages[messageIndex].actions;
    if (actions.isEmpty()) {
        if (onDone)
            onDone();
        return;
    }
    m_client->applyAiActions(actions, [this, messageIndex, onDone = std::move(onDone)](bool ok, const QString &summary, bool reload) {
        if (messageIndex >= 0 && messageIndex < m_messages.size()) {
            m_messages[messageIndex].actionsApplied = ok;
            m_messages[messageIndex].actionResult = summary;
            saveSession();
            rebuildMessages();
        }
        if (reload)
            emit settingsReloadNeeded();
        m_client->refreshAiContext(m_includeDesktop, m_includeCodebase);
        m_client->refreshGithubStatus();
        emit said(summary, !ok);
        if (onDone)
            onDone();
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
            ? QStringLiteral("Commit on dev, strip all Dev AI Prompter code, and push release updates to origin/main")
            : QStringLiteral("Sign in to GitHub in your browser, then push release-only updates to origin/main"));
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
        QString ready = QStringLiteral("Ready · %1 (%2)").arg(m->label, providerTitle(m->provider));
        if (!m_pendingImages.isEmpty()) {
            ready += m_pendingImages.size() == 1
                ? QStringLiteral(" · 1 screenshot attached")
                : QStringLiteral(" · %1 screenshots attached").arg(m_pendingImages.size());
        }
        m_status->setText(ready);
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

int AiPrompterPage::currentTurnStartIndex() const {
    for (int i = int(m_messages.size()) - 1; i >= 0; --i) {
        if (m_messages[i].role == QLatin1String("user"))
            return i;
    }
    return 0;
}

int AiPrompterPage::previousPromptCount() const {
    const int start = currentTurnStartIndex();
    if (start <= 0)
        return 0;
    int count = 0;
    for (int i = 0; i < start; ++i) {
        if (m_messages[i].role == QLatin1String("user"))
            ++count;
    }
    return qMax(1, count);
}

int AiPrompterPage::visibleMessageCount() const {
    if (m_messages.isEmpty())
        return 0;
    if (m_showHistory)
        return int(m_messages.size());
    return int(m_messages.size()) - currentTurnStartIndex();
}

void AiPrompterPage::setHistoryExpanded(bool expanded) {
    if (m_showHistory == expanded)
        return;
    m_showHistory = expanded;
    rebuildMessages();
}

QWidget *AiPrompterPage::buildMessageCard(int i, QWidget *parent) {
    const ChatMessage &msg = m_messages[i];
    auto *card = new Card(parent);
    card->setObjectName(QStringLiteral("aiMessageCard"));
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

    if (!msg.images.isEmpty()) {
        auto *imgRow = new QHBoxLayout;
        imgRow->setContentsMargins(0, 2, 0, 0);
        imgRow->setSpacing(8);
        for (const QString &imgPath : msg.images) {
            QPixmap pm;
            QString tip = QFileInfo(imgPath).fileName();
            if (QFileInfo::exists(imgPath)) {
                QImageReader reader(imgPath);
                reader.setAutoTransform(true);
                const QImage loaded = reader.read();
                if (!loaded.isNull()) {
                    tip = QStringLiteral("%1 (%2×%3) — click to open")
                              .arg(QFileInfo(imgPath).fileName())
                              .arg(loaded.width())
                              .arg(loaded.height());
                    pm = QPixmap::fromImage(
                        loaded.scaled(264, 168, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
                }
            } else {
                tip = QStringLiteral("%1 (file no longer exists)").arg(QFileInfo(imgPath).fileName());
            }
            auto *chip = new ImageThumbChip(
                pm, tip, QSize(132, 84),
                [this, imgPath] {
                    if (!m_client->isDemo() && QFileInfo::exists(imgPath))
                        QDesktopServices::openUrl(QUrl::fromLocalFile(imgPath));
                },
                {}, card);
            imgRow->addWidget(chip);
        }
        imgRow->addStretch(1);
        col->addLayout(imgRow);
    }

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

    return card;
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

    const int turnStart = currentTurnStartIndex();
    if (turnStart > 0) {
        const int prevPrompts = previousPromptCount();
        auto *historyBar = new Card(m_feedHost);
        historyBar->setObjectName(QStringLiteral("aiHistoryBar"));
        auto *hrow = new QHBoxLayout(historyBar);
        hrow->setContentsMargins(14, 8, 14, 8);
        hrow->setSpacing(10);

        const QString label = m_showHistory
            ? (prevPrompts == 1 ? QStringLiteral("Showing 1 previous prompt")
                                : QStringLiteral("Showing %1 previous prompts").arg(prevPrompts))
            : (prevPrompts == 1 ? QStringLiteral("1 previous prompt hidden")
                                : QStringLiteral("%1 previous prompts hidden").arg(prevPrompts));
        hrow->addWidget(new Ink(label, 12, QFont::DemiBold, Ink::Soft, historyBar));
        hrow->addStretch(1);

        auto *toggleBtn = new PaperButton(
            m_showHistory ? QStringLiteral("Hide history") : QStringLiteral("Show history"),
            false, historyBar);
        toggleBtn->setObjectName(QStringLiteral("aiHistoryToggle"));
        connect(toggleBtn, &PaperButton::clicked, this, [this] { setHistoryExpanded(!m_showHistory); });
        hrow->addWidget(toggleBtn);
        m_feedLayout->addWidget(historyBar);

        if (m_showHistory) {
            for (int i = 0; i < turnStart; ++i)
                m_feedLayout->addWidget(buildMessageCard(i, m_feedHost));
            m_feedLayout->addWidget(
                new Ink(QStringLiteral("Current prompt"), 11, QFont::DemiBold, Ink::Faint, m_feedHost));
        }
    }

    for (int i = turnStart; i < m_messages.size(); ++i)
        m_feedLayout->addWidget(buildMessageCard(i, m_feedHost));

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
