#include "disabled.h"
#include "chrome.h"
#include "displaymanager.h"
#include "prismmark.h"
#include "style.h"
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

DisabledDialog::DisabledDialog(bool advanced) {
    setWindowTitle(tr("Origami"));
    setMinimumWidth(540);
    const auto &st = Style::get();
    auto pal = palette();
    pal.setColor(QPalette::Window, st.ground());
    pal.setColor(QPalette::WindowText, st.ink());
    pal.setColor(QPalette::Button, st.paperHi());
    pal.setColor(QPalette::ButtonText, st.ink());
    pal.setColor(QPalette::Highlight, st.accent());
    setPalette(pal);
    auto *col = new QVBoxLayout(this);
    col->setContentsMargins(28, 26, 28, 24);
    col->setSpacing(18);
    auto *header = new QHBoxLayout;
    auto *mark = new PrismMark;
    mark->setFixedSize(40, 40);
    header->addWidget(mark);
    header->addWidget(new Ink(tr("Origami is disabled"), 23, QFont::Bold), 1);
    col->addLayout(header);
    auto *tabs = new ChipRow;
    tabs->setObjectName("disabledTabs");
    tabs->setChips({{"status", tr("Overview")}, {"advanced", tr("Advanced")}});
    col->addWidget(tabs, 0, Qt::AlignLeft);
    auto *card = new Card;
    auto *box = new QVBoxLayout(card);
    box->setContentsMargins(20, 18, 20, 18);
    box->setSpacing(12);
    auto *title = new Ink({}, 16, QFont::DemiBold);
    auto *detail = new Ink({}, 14, QFont::Normal, Ink::Soft);
    detail->setWordWrap(true);
    detail->setMaximumWidth(456);
    box->addWidget(title);
    box->addWidget(detail);
    auto *enable = new PaperButton(tr("Enable Origami"), true);
    enable->setObjectName("enableOrigami");
    auto *remove = new PaperButton(tr("Remove Origami…"));
    remove->setObjectName("removeOrigami");
    box->addWidget(enable, 0, Qt::AlignLeft);
    box->addWidget(remove, 0, Qt::AlignLeft);
    col->addWidget(card);
    auto *close = new PaperButton(tr("Close"));
    col->addWidget(close, 0, Qt::AlignRight);
    const auto select = [=](const QString &id) {
        bool show = id == "advanced";
        tabs->setCurrent(id);
        title->setText(show ? tr("Remove from this computer") : tr("Your setup is saved"));
        detail->setText(show ? tr("Restore tracked desktop changes and remove the Omarchy plugin, app, helpers and settings. You can keep your themes and wallpapers.")
                             : tr("Origami stays off across logins. Enable it to start the background service and restore your previous modules."));
        enable->setVisible(!show);
        remove->setVisible(show);
    };
    connect(tabs, &ChipRow::picked, this, select);
    select(advanced ? "advanced" : "status");
    connect(close, &PaperButton::clicked, this, &DisabledDialog::reject);
    connect(enable, &PaperButton::clicked, this, &QDialog::accept);
    connect(remove, &PaperButton::clicked, this, &DisabledDialog::removeInstallation);
}

void DisabledDialog::reject() {
    if (!busy)
        QDialog::reject();
}

void DisabledDialog::removeInstallation() {
    if (busy)
        return;
    const QString script = QDir::homePath() + "/.config/omarchy/plugins/omagami/plugin/omagami/remove.py";
    if (!QFileInfo::exists(script)) {
        QMessageBox::warning(this, tr("Origami"), tr("This installer only handles the Omarchy plugin. No files were removed."));
        return;
    }
    QMessageBox confirm(this);
    confirm.setWindowTitle(tr("Remove Origami"));
    confirm.setIcon(QMessageBox::Warning);
    confirm.setText(tr("Remove Origami now?"));
    confirm.setInformativeText(tr("This deletes settings, profiles and installed modules. The plugin source goes to Trash. The app will close after removal."));
    auto *keep = new QCheckBox(tr("Keep created themes and downloaded wallpapers"));
    keep->setChecked(true);
    confirm.setCheckBox(keep);
    auto *action = confirm.addButton(tr("Remove Origami"), QMessageBox::DestructiveRole);
    confirm.setDefaultButton(confirm.addButton(QMessageBox::Cancel));
    confirm.exec();
    if (confirm.clickedButton() != action)
        return;
    busy = true;
    setEnabled(false);
    setWindowTitle(tr("Removing Origami…"));
    auto *process = new QProcess(this);
    const auto finish = [this, process](bool ok) {
        if (!busy)
            return;
        busy = false;
        process->deleteLater();
        if (ok) {
            reject();
            return;
        }
        setEnabled(true);
        setWindowTitle(tr("Origami"));
        const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed();
        QMessageBox::critical(this, tr("Removal stopped"), error.isEmpty() ? process->errorString() : error);
    };
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) finish(false);
    });
    connect(process, &QProcess::finished, this, [finish](int code, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit && code == 0);
    });
    process->start("/usr/bin/python3", {"-I", script, keep->isChecked() ? "--keep-art" : "--remove-art"});
}
