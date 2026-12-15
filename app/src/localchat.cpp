#include "localchat.h"
#include "style.h"
#include <QComboBox>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>

static QNetworkRequest localRequest(quint16 port, const QString &path) {
    QNetworkRequest req(QUrl(QString("http://127.0.0.1:%1/api/").arg(port) + path));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setTransferTimeout(120000);
    return req;
}

LocalChat::LocalChat(QWidget *parent, quint16 port) : QWidget(parent), port(port) {
    network.setProxy(QNetworkProxy::NoProxy);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 10, 20, 12);
    auto top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Local agent"), this));
    models = new QComboBox(this);
    models->setAccessibleName(tr("Ollama model"));
    top->addWidget(models, 1);
    auto clear = new QPushButton(tr("New chat"), this);
    top->addWidget(clear);
    layout->addLayout(top);
    conversation = new QTextEdit(this);
    conversation->setReadOnly(true);
    conversation->setFocusPolicy(Qt::NoFocus);
    conversation->setPlaceholderText(tr("Ask a question in the search bar above. Only this conversation goes "
                                        "to local Ollama."));
    layout->addWidget(conversation);
    auto bottom = new QHBoxLayout;
    info = new QLabel(this);
    info->setTextFormat(Qt::PlainText);
    info->setWordWrap(true);
    bottom->addWidget(info, 1);
    action = new QPushButton(this);
    bottom->addWidget(action);
    layout->addLayout(bottom);
    for (auto button : {clear, action})
        button->setFocusPolicy(Qt::NoFocus);
    models->setFocusPolicy(Qt::NoFocus);
    auto style = [this] {
        auto &s = Style::get();
        setStyleSheet(QString("QLabel,QTextEdit,QComboBox,QPushButton { color:%1; "
                              "font-size:14px; }"
                              "QTextEdit,QComboBox,QPushButton { background:%2; border:1px "
                              "solid %3; border-radius:8px; padding:7px; }"
                              "QPushButton:hover { border-color:%4; }")
                          .arg(s.ink().name(), s.paper().name(), s.line().name(), s.accent().name()));
    };
    style();
    connect(&Style::get(), &Style::changed, this, style);
    connect(clear, &QPushButton::clicked, this, &LocalChat::reset);
    connect(models, &QComboBox::currentIndexChanged, this, [this] {
        QSettings("Origami", "Spotlight").setValue("localModel", models->currentText());
        reset();
    });
    connect(action, &QPushButton::clicked, this, &LocalChat::setup);
    connect(&installer, &QProcess::finished, this, [this](int code) {
        if (code == 0)
            startServer();
        else
            status(tr("Installation cancelled or failed."), tr("Retry"));
    });
    connect(&installer, &QProcess::errorOccurred, this,
            [this] { status(tr("Install Ollama with your package manager, then retry."), tr("Retry")); });

    server.setStandardErrorFile(QProcess::nullDevice());
    server.setStandardOutputFile(QProcess::nullDevice());
}

void LocalChat::status(const QString &message, const QString &button) {
    busy = button.isEmpty();
    models->setEnabled(!busy);
    info->setText(message.left(180));
    action->setText(button);
    action->setVisible(!button.isEmpty());
}

void LocalChat::reset() {
    if (!pending.isEmpty() && active)
        active->abort();
    history = {};
    conversation->clear();
}

void LocalChat::discover(int retries) {
    if (retries < 0 && busy)
        return;
    needsModel = false;
    status(tr("Connecting to local Ollama…"));
    auto request = localRequest(port, "tags");
    request.setTransferTimeout(3000);
    active = network.get(request);
    connect(active, &QNetworkReply::finished, this, [this, retries] {
        auto reply = active;
        active = nullptr;
        reply->deleteLater();
        auto tags = QJsonDocument::fromJson(reply->readAll()).object();
        if (reply->error() != QNetworkReply::NoError || !tags["models"].isArray()) {
            if (retries < 0 && reply->error() == QNetworkReply::ConnectionRefusedError &&
                !QStandardPaths::findExecutable("ollama").isEmpty() &&
                QSettings("Origami", "Spotlight").value("startLocalOllama").toBool()) {
                startServer();
                return;
            }
            if (retries > 0 && reply->error() == QNetworkReply::ConnectionRefusedError) {
                QTimer::singleShot(300, this, [this, retries] { discover(retries - 1); });
                return;
            }
            const QSignalBlocker blocker(models);
            models->clear();
            reset();
            if (QStandardPaths::findExecutable("ollama").isEmpty())
                status(tr("Install Ollama via pacman. Reopen ai after authorising."), tr("Install Ollama"));
            else
                status(tr("Start Ollama now and on future visits to local chat."), tr("Start Ollama"));
            return;
        }
        if (server.state() == QProcess::Running)
            QSettings("Origami", "Spotlight").setValue("startLocalOllama", true);
        const auto previous = models->currentText();
        const QSignalBlocker blocker(models);
        models->clear();
        for (auto item : tags["models"].toArray()) {
            auto model = item.toObject();
            auto name = model["name"].toString();
            if (!name.isEmpty() && !name.contains("cloud", Qt::CaseInsensitive) && !model.contains("remote_model") &&
                !model.contains("remote_host"))
                models->addItem(name);
        }
        if (!models->count()) {
            reset();
            needsModel = true;
            status(tr("Download qwen2.5:1.5b for local chat (about 1 GB)."), tr("Download model"));
            return;
        }
        models->setCurrentText(QSettings("Origami", "Spotlight").value("localModel").toString());
        if (!previous.isEmpty() && previous != models->currentText())
            reset();
        status(tr("Enter to send · Esc to return to search"), tr("Send"));
    });
}

void LocalChat::startServer() {
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("OLLAMA_HOST", "127.0.0.1:11434");
    env.insert("OLLAMA_NO_CLOUD", "1");
    server.setProcessEnvironment(env);
    if (server.state() == QProcess::NotRunning)
        server.start("ollama", {"serve"});
    discover(20);
}

void LocalChat::setup() {
    if (active) {
        active->abort();
        return;
    }
    if (busy)
        return;
    if (models->count()) {
        emit sendRequested();
        return;
    }
    if (needsModel) {
        stream("pull", {{"model", "qwen2.5:1.5b"}});
    } else if (!QStandardPaths::findExecutable("ollama").isEmpty()) {
        startServer();
    } else if (QFileInfo::exists("/usr/bin/pacman")) {
        status(tr("Installing Ollama…"));
        emit installing();
        installer.start("pkexec", {"/usr/bin/pacman", "-S", "--needed", "--noconfirm", "ollama"});
    } else
        status(tr("Install Ollama with your package manager, then retry."), tr("Retry"));
}

void LocalChat::submit(const QString &question) {
    if (busy || !models->count() || question.isEmpty())
        return;
    pending = question;
    conversation->append(tr("You"));
    conversation->moveCursor(QTextCursor::End);
    conversation->insertPlainText("\n" + question + "\n\n" + tr("Assistant") + "\n");
    auto messages = history;
    messages.append(QJsonObject{{"role", "user"}, {"content", question}});
    stream("chat", {{"messages", messages}, {"model", models->currentText()}, {"stream", true}});
    emit sent();
}

void LocalChat::stream(const QString &path, const QJsonObject &body) {
    bool chat = path == "chat";
    status(chat ? tr("Thinking…") : tr("Starting download…"));
    action->setText(tr("Stop"));
    action->show();
    active = network.post(localRequest(port, path), QJsonDocument(body).toJson());
    connect(active, &QNetworkReply::readyRead, this, [this, chat] {
        while (active->canReadLine()) {
            auto row = QJsonDocument::fromJson(active->readLine()).object();
            if (row.contains("error"))
                active->setProperty("failure", row["error"].toString());
            if (chat) {
                auto part = row["message"].toObject()["content"].toString();
                conversation->moveCursor(QTextCursor::End);
                conversation->insertPlainText(part);
                active->setProperty("answer", active->property("answer").toString() + part);
                if (row["done"].toBool())
                    active->setProperty("complete", true);
            } else {
                auto total = row["total"].toDouble();
                info->setText(row["status"].toString() +
                              (total > 0 ? QString(" %1%").arg(int(100 * row["completed"].toDouble() / total)) : ""));
                if (row["status"] == "success")
                    active->setProperty("complete", true);
            }
        }
    });
    connect(active, &QNetworkReply::finished, this, [this, chat] {
        auto reply = active;
        active = nullptr;
        reply->deleteLater();
        auto answer = reply->property("answer").toString();
        auto error = reply->property("failure").toString();
        auto question = std::exchange(pending, {});
        if (reply->error() != QNetworkReply::NoError || !reply->property("complete").toBool() || (chat && answer.isEmpty()) ||
            !error.isEmpty()) {
            if (error.isEmpty())
                error = reply->error() == QNetworkReply::NoError ? tr("Incomplete Ollama response") : reply->errorString();
            status(error, chat ? tr("Send") : tr("Download model"));
        } else if (chat) {
            history.append(QJsonObject{{"role", "user"}, {"content", question}});
            history.append(QJsonObject{{"role", "assistant"}, {"content", answer}});
            while (history.size() > 20)
                history.removeFirst();
            status(tr("Ask a follow-up · Esc to return to search"), tr("Send"));
        } else {
            busy = false;
            discover();
        }
    });
}
