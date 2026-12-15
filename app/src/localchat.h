#pragma once
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QProcess>
#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QTextEdit;

class LocalChat : public QWidget {
    Q_OBJECT
public:
    explicit LocalChat(QWidget *parent, quint16 port = 11434);
    void discover(int retries = -1);
    void submit(const QString &question);

signals:
    void sendRequested();
    void sent();
    void installing();

private:
    const quint16 port;
    bool needsModel = false;
    void setup();
    void startServer();
    void status(const QString &message, const QString &action = {});
    void stream(const QString &path, const QJsonObject &body);
    void reset();
    QNetworkAccessManager network;
    QProcess server, installer;
    QNetworkReply *active = nullptr;
    QComboBox *models;
    QLabel *info;
    QPushButton *action;
    QTextEdit *conversation;
    QJsonArray history;
    QString pending;
    bool busy = false;
};
