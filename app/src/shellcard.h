#pragma once

#include <QStringList>
#include <QWidget>
#include <functional>

#include "chrome.h"
#include "origamiclient.h"

class FoldSwitch;
class PaperButton;
class QHBoxLayout;

// One custom shell on the Shells page: what it is and where it comes from,
// the packages it needs, and what can be done with it now. Anything that
// installs packages or removes the shell is asked inside the card first.
class ShellCard : public Card {
    Q_OBJECT

public:
    ShellCard(OrigamiClient *client, const QString &id, QWidget *parent = nullptr);
    QString id() const { return m_id; }
    // The question being asked, or empty.
    bool waitingPackages() const { return m_waitingPackages; }
    QString asking() const;
    // Buttons by what they do: "install", "start", "stop", "update", "remove",
    // and "yes" / "no" while asking.
    PaperButton *button(const QString &what) const;
    FoldSwitch *atLogin() const { return m_atLogin; }
    void refresh();

signals:
    void actionsChanged();
    void said(const QString &message, bool problem);

private:
    void ask(const QString &question, const QString &yes, const QString &no, std::function<void()> onYes);
    void install();
    void remove();

    OrigamiClient *m_client;
    QString m_id;
    Ink *m_name, *m_state, *m_about, *m_source, *m_needs, *m_busy;
    QWidget *m_ask, *m_actions, *m_loginRow;
    Ink *m_question;
    PaperButton *m_yes, *m_no;
    QHBoxLayout *m_row;
    QMap<QString, PaperButton *> m_buttons;
    FoldSwitch *m_atLogin;
    std::function<void()> m_onYes;
    // Packages just installed for it, waiting for the install to use them.
    QStringList m_got;
    bool m_waitingPackages = false;
    bool m_removing = false;
    // Packages to offer for removal once it's gone.
    QStringList m_leftovers;
};

// Every shell Origami offers, one card each, kept as they change.
class ShellList : public QWidget {
    Q_OBJECT

public:
    explicit ShellList(OrigamiClient *client, QWidget *parent = nullptr);
    ShellCard *card(const QString &id) const;

signals:
    void actionsChanged();
    void said(const QString &message, bool problem);

private:
    void rebuild();
    OrigamiClient *m_client;
    QList<ShellCard *> m_cards;
};
