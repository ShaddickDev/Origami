#include "shellcard.h"

#include <algorithm>

#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include "foldswitch.h"
#include "prismmark.h"

using Shell = OrigamiClient::Shell;

// https://github.com/a/b → github.com/a/b
static QString shortRepo(const QString &repo) {
    QString r = repo;
    r.remove(QStringLiteral("https://"));
    return r;
}

ShellCard::ShellCard(OrigamiClient *client, const QString &id, QWidget *parent)
    : Card(parent), m_client(client), m_id(id) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(24, 20, 24, 20);
    col->setSpacing(6);

    auto *top = new QHBoxLayout;
    m_name = new Ink(QString(), 18, QFont::Bold);
    m_state = new Ink(QString(), 12, QFont::Bold, Ink::Soft);
    top->addWidget(m_name);
    top->addStretch(1);
    top->addWidget(m_state);
    col->addLayout(top);
    m_about = new Ink(QString(), 13, QFont::Normal, Ink::Soft);
    m_about->setWordWrap(true);
    col->addWidget(m_about);
    m_source = new Ink(QString(), 12, QFont::Normal, Ink::Faint);
    m_source->setWordWrap(true);
    col->addWidget(m_source);
    m_needs = new Ink(QString(), 12, QFont::Normal, Ink::Faint);
    m_needs->setWordWrap(true);
    col->addWidget(m_needs);
    m_busy = new Ink(QString(), 13, QFont::DemiBold);
    m_busy->setWordWrap(true);
    col->addWidget(m_busy);

    // A question, in place of the buttons while it's asked.
    m_ask = new QWidget;
    auto *askCol = new QVBoxLayout(m_ask);
    askCol->setContentsMargins(0, 8, 0, 0);
    askCol->setSpacing(10);
    m_question = new Ink(QString(), 13, QFont::DemiBold);
    m_question->setWordWrap(true);
    askCol->addWidget(m_question);
    auto *askRow = new QHBoxLayout;
    askRow->addStretch(1);
    m_no = new PaperButton(QString());
    m_yes = new PaperButton(QString(), true);
    askRow->addWidget(m_no);
    askRow->addWidget(m_yes);
    askCol->addLayout(askRow);
    connect(m_no, &PaperButton::clicked, this, [this] {
        m_ask->hide();
        m_onYes = {};
        refresh();
    });
    connect(m_yes, &PaperButton::clicked, this, [this] {
        m_ask->hide();
        if (auto f = std::exchange(m_onYes, {}))
            f();
        refresh();
    });
    m_ask->hide();
    col->addWidget(m_ask);

    m_actions = new QWidget;
    m_row = new QHBoxLayout(m_actions);
    m_row->setContentsMargins(0, 8, 0, 0);
    const auto add = [this](const QString &what, const QString &text, bool accent) {
        auto *b = new PaperButton(text, accent);
        m_buttons.insert(what, b);
        m_row->addWidget(b);
        return b;
    };
    connect(add("install", tr("Install"), true), &PaperButton::clicked, this, &ShellCard::install);
    connect(add("start", tr("Start"), true), &PaperButton::clicked, this, [this] { m_client->runShell(m_id, true); });
    connect(add("stop", tr("Stop"), false), &PaperButton::clicked, this, [this] { m_client->runShell(m_id, false); });
    connect(add("update", tr("Update"), false), &PaperButton::clicked, this, &ShellCard::install);
    m_row->addStretch(1);
    connect(add("remove", tr("Remove…"), false), &PaperButton::clicked, this, &ShellCard::remove);
    col->addWidget(m_actions);

    m_loginRow = new QWidget;
    auto *login = new QHBoxLayout(m_loginRow);
    login->setContentsMargins(0, 6, 0, 0);
    login->addWidget(new Ink(tr("Start it when you log in"), 13));
    login->addStretch(1);
    m_atLogin = new FoldSwitch;
    m_atLogin->setAccessibleName(tr("Start it when you log in"));
    login->addWidget(m_atLogin);
    connect(m_atLogin, &FoldSwitch::toggled, this, [this](bool on) { m_client->setShellAtLogin(m_id, on); });
    col->addWidget(m_loginRow);

    connect(client, &OrigamiClient::shellsChanged, this, &ShellCard::refresh);
    connect(client, &OrigamiClient::packagesDone, this, [this](bool ok) {
        if (!m_waitingPackages)
            return;
        m_waitingPackages = false;
        if (!ok) {
            m_got.clear();
            emit said(tr("The packages weren't installed, so nothing else was changed."), true);
            refresh();
            return;
        }
        // Built with the packages that were just added, remembered with it.
        m_client->installShell(m_id, std::exchange(m_got, {}));
    });
    connect(client, &OrigamiClient::shellDone, this,
            [this](const QString &id, bool ok, const QString &error, const QStringList &) {
                if (id != m_id)
                    return;
                const bool wasRemoving = std::exchange(m_removing, false);
                const Shell s = m_client->shell(m_id);
                if (!ok) {
                    m_leftovers.clear();
                    emit said(tr("%1: %2").arg(s.name.isEmpty() ? m_id : s.name, error), true);
                    return;
                }
                if (wasRemoving && !m_leftovers.isEmpty()) {
                    const QStringList left = std::exchange(m_leftovers, {});
                    ask(tr("%1 is gone. These packages were installed for it, and nothing else needs them: %2. "
                           "Remove them too? Your package manager asks for your password in a terminal.")
                            .arg(s.name, left.join(QStringLiteral(", "))),
                        tr("Remove packages"), tr("Keep them"), [this, left] { m_client->changePackages(left, false); });
                }
            });
    refresh();
}

QString ShellCard::asking() const { return m_ask->isHidden() ? QString() : m_question->text(); }

PaperButton *ShellCard::button(const QString &what) const {
    if (what == "yes")
        return m_yes;
    if (what == "no")
        return m_no;
    return m_buttons.value(what);
}

void ShellCard::ask(const QString &question, const QString &yes, const QString &no, std::function<void()> onYes) {
    m_question->setText(question);
    m_yes->setText(yes);
    m_no->setText(no);
    m_onYes = std::move(onYes);
    m_ask->show();
    refresh();
    m_yes->setFocus();
}

void ShellCard::install() {
    const Shell s = m_client->shell(m_id);
    if (s.missing.isEmpty()) {
        m_client->installShell(m_id, {});
        return;
    }
    const QStringList missing = s.missing;
    ask(tr("%1 needs %n packages that aren't installed: %2. Install them first? Your package manager asks for your password in a "
           "terminal, then %1 is fetched and built.",
           "", int(missing.size()))
            .arg(s.name, missing.join(QStringLiteral(", "))),
        tr("Install packages"), tr("Not now"), [this, missing] {
            m_got = missing;
            m_waitingPackages = true;
            m_client->changePackages(missing, true);
        });
}

void ShellCard::remove() {
    const Shell s = m_client->shell(m_id);
    ask(tr("Remove %1? Origami will stop it and remove its managed files, settings and login entry.")
            .arg(s.name),
        tr("Remove"), tr("Keep it"), [this] {
            // Asked before it goes: afterwards nothing remembers them.
            QPointer<ShellCard> self(this);
            m_client->shellLeftovers(m_id, [self](const QStringList &left) {
                if (!self)
                    return;
                self->m_leftovers = left;
                self->m_removing = true;
                self->m_client->removeShell(self->m_id);
            });
        });
}

void ShellCard::refresh() {
    const Shell s = m_client->shell(m_id);
    const bool busy = m_client->busyShell() == m_id;
    const bool otherBusy = !m_client->busyShell().isEmpty() && !busy;
    const bool asking = !m_ask->isHidden();
    m_name->setText(s.name);
    m_about->setText(s.description);
    QStringList source = {tr("%1 at %2").arg(shortRepo(s.repo), s.commit.left(7))};
    if (!s.licence.isEmpty())
        source << s.licence;
    m_source->setText(source.join(QStringLiteral(" · ")));
    if (!s.missing.isEmpty() && !s.installed)
        m_needs->setText(tr("Needs %1. Not installed yet: %2.")
                             .arg(s.needs.join(QStringLiteral(", ")), s.missing.join(QStringLiteral(", "))));
    else
        m_needs->setText(s.needs.isEmpty() ? QString() : tr("Needs %1.").arg(s.needs.join(QStringLiteral(", "))));
    QString state;
    if (!s.fits)
        state = tr("Not for this desktop");
    else if (s.running)
        state = tr("Running");
    else if (s.update)
        state = tr("Update ready");
    else if (s.installed)
        state = tr("Installed");
    else
        state = tr("Not installed");
    m_state->setText(state.toUpper());
    m_busy->setVisible(busy || m_waitingPackages);
    m_busy->setText(m_waitingPackages ? tr("Installing packages in the terminal…")
                    : s.installed ? tr("Working on it…")
                                  : tr("Fetching and building %1. This can take a few minutes…").arg(s.name));
    m_actions->setVisible(!asking);
    const bool idle = !busy && !otherBusy && !m_waitingPackages;
    const bool free = idle && s.fits;
    m_buttons["install"]->setVisible(!s.installed);
    m_buttons["start"]->setVisible(s.installed && !s.running);
    m_buttons["stop"]->setVisible(s.installed && s.running);
    m_buttons["update"]->setVisible(s.installed && s.update);
    m_buttons["remove"]->setVisible(s.installed);
    for (PaperButton *b : std::as_const(m_buttons))
        b->setEnabled(free);
    m_buttons["remove"]->setEnabled(idle);
    m_buttons["stop"]->setEnabled(idle);
    m_loginRow->setVisible(s.installed && !asking);
    const QSignalBlocker quiet(m_atLogin);
    m_atLogin->setChecked(s.atLogin);
    m_atLogin->setEnabled(free);
    emit actionsChanged();
}

ShellList::ShellList(OrigamiClient *client, QWidget *parent) : QWidget(parent), m_client(client) {
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(14);
    auto *panel = new Card;
    auto *form = new QVBoxLayout(panel);
    form->setContentsMargins(18, 14, 18, 14);
    form->setSpacing(8);
    auto *row = new QHBoxLayout;
    form->addWidget(new Ink(tr("Add a shell"), 18, QFont::Bold));
    auto *input = new QPlainTextEdit;
    input->setAccessibleName(tr("GitHub link or install commands"));
    input->setPlaceholderText(QStringLiteral("https://github.com/owner/repo"));
    input->setFixedHeight(input->fontMetrics().lineSpacing() * 2 + 12);
    row->addWidget(input, 1);
    auto *check = new PaperButton(tr("Review shell"), true);
    row->addWidget(check, 0, Qt::AlignVCenter);
    form->addLayout(row);
    auto *problem = new Ink({}, 13, QFont::Normal, Ink::Soft);
    problem->setTextFormat(Qt::PlainText);
    problem->setWordWrap(true);
    problem->hide();
    form->addWidget(problem);
    col->addWidget(panel);
    const auto sync = [this, client, input, check] {
        const bool idle = client->busyShell().isEmpty() &&
                          std::none_of(m_cards.cbegin(), m_cards.cend(), [](ShellCard *c) {
                              return c->waitingPackages() || !c->asking().isEmpty();
                          });
        input->setReadOnly(!idle);
        check->setEnabled(idle && !input->toPlainText().trimmed().isEmpty());
        check->setText(client->busyShell() == "@check" ? tr("Checking…") : tr("Review shell"));
    };
    connect(input, &QPlainTextEdit::textChanged, this, [client, problem, sync] {
        problem->hide();
        client->checkShell({});
        sync();
    });
    connect(check, &PaperButton::clicked, this, [client, input, problem] {
        problem->hide();
        client->checkShell(input->toPlainText().trimmed());
    });
    connect(client, &OrigamiClient::shellChecked, this, [problem](const QString &error) {
        problem->setText(error);
        problem->setVisible(!error.isEmpty());
    });
    connect(client, &OrigamiClient::shellsChanged, this, sync);
    connect(this, &ShellList::actionsChanged, this, sync);
    sync();
    connect(client, &OrigamiClient::shellsChanged, this, &ShellList::rebuild);
    rebuild();
}

ShellCard *ShellList::card(const QString &id) const {
    for (ShellCard *c : m_cards)
        if (c->id() == id)
            return c;
    return nullptr;
}

void ShellList::rebuild() {
    // Cards stay as they are (a question being asked included); only shells
    // that came or went change the list.
    QStringList ids;
    for (const auto &s : m_client->shells())
        ids << s.id;
    for (int i = int(m_cards.size()) - 1; i >= 0; --i)
        if (!ids.contains(m_cards[i]->id()) && m_cards[i]->asking().isEmpty())
            delete m_cards.takeAt(i);
    auto *col = static_cast<QVBoxLayout *>(layout());
    for (const QString &id : ids)
        if (!card(id)) {
            auto *c = new ShellCard(m_client, id);
            connect(c, &ShellCard::said, this, &ShellList::said);
            connect(c, &ShellCard::actionsChanged, this, &ShellList::actionsChanged);
            for (const auto &key : {"yes", "no"})
                connect(c->button(key), &PaperButton::clicked, this, &ShellList::rebuild, Qt::QueuedConnection);
            m_cards << c;
            col->insertWidget(ids.indexOf(id) + 1, c);
        }
}
