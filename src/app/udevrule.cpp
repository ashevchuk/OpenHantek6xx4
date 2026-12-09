// SPDX-License-Identifier: GPL-3.0-or-later

#include "udevrule.h"

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QVBoxLayout>

#include <algorithm>

namespace {

const char *RULE_RESOURCE = ":/70-hantek6254.rules";
const char *RULE_PATH = "/etc/udev/rules.d/70-hantek6254.rules";
// Re-reading the rules and replaying the device's event applies the
// "uaccess" tag at once: the scope connects without being replugged.
const char *APPLY = "udevadm control --reload-rules && "
                    "udevadm trigger --subsystem-match=usb --attr-match=idVendor=04b5 --attr-match=idProduct=6cde";
constexpr int PKEXEC_DISMISSED = 126; // the authentication dialog was cancelled
constexpr int PKEXEC_NOT_AUTHORIZED = 127;
constexpr int CRASHED = -1;           // killed by a signal: its exit code means nothing

QByteArray ruleText()
{
    QFile f(RULE_RESOURCE);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QString manualCommands()
{
    return QStringLiteral("sudo tee %1 <<'EOF'\n%2EOF\n"
                          "sudo udevadm control --reload-rules\n"
                          "sudo udevadm trigger --subsystem-match=usb \\\n"
                          "    --attr-match=idVendor=04b5 --attr-match=idProduct=6cde\n")
        .arg(QString::fromLatin1(RULE_PATH), QString::fromUtf8(ruleText()));
}

} // namespace

UdevRuleInstaller::UdevRuleInstaller(QWidget *window) : QObject(window), window_(window) {}

void UdevRuleInstaller::offer()
{
    if (offered_)
        return;
    offered_ = true;
    showDialog(QString());
}

void UdevRuleInstaller::showDialog(const QString &error)
{
    const bool canInstall = !QStandardPaths::findExecutable("pkexec").isEmpty() && !ruleText().isEmpty();
    QDialog dialog(window_);
    dialog.setWindowTitle(tr("USB access"));
    auto *layout = new QVBoxLayout(&dialog);
    if (!error.isEmpty()) {
        auto *failed = new QLabel(error);
        failed->setWordWrap(true);
        layout->addWidget(failed);
    }
    auto *intro = new QLabel(tr("The Hantek 6254BD is plugged in, but this user may not open it: the udev rule that "
                                "gives the desktop session access is not installed. Either install it here (the "
                                "administrator password is asked once), or run these commands in a terminal. "
                                "The scope then connects without being replugged."));
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto *commands = new QPlainTextEdit(manualCommands());
    commands->setReadOnly(true);
    commands->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    commands->setLineWrapMode(QPlainTextEdit::NoWrap);
    // Sized to show every line whole: the commands are meant to be read before they are run.
    const QStringList lines = manualCommands().split('\n');
    int width = 0;
    for (const QString &line : lines)
        width = std::max(width, commands->fontMetrics().horizontalAdvance(line));
    const int margin = 2 * (commands->frameWidth() + int(commands->document()->documentMargin()));
    commands->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff); // the height fits every line
    commands->setMinimumWidth(width + margin + commands->fontMetrics().averageCharWidth());
    commands->setFixedHeight(commands->fontMetrics().lineSpacing() * int(lines.size()) + margin);
    layout->addWidget(commands);
    if (!canInstall) {
        auto *note = new QLabel(tr("Installing from here needs pkexec (polkit), which is not available."));
        note->setWordWrap(true);
        layout->addWidget(note);
    }
    auto *buttons = new QDialogButtonBox;
    auto *install = buttons->addButton(tr("Install"), QDialogButtonBox::AcceptRole);
    install->setEnabled(canInstall);
    auto *copy = buttons->addButton(tr("Copy commands"), QDialogButtonBox::ActionRole);
    buttons->addButton(QDialogButtonBox::Close);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(copy, &QPushButton::clicked, &dialog, [] { QApplication::clipboard()->setText(manualCommands()); });
    if (canInstall)
        install->setDefault(true);
    if (dialog.exec() == QDialog::Accepted)
        this->install();
}

void UdevRuleInstaller::install()
{
    // Root cannot read files inside a mounted AppImage, so the rule goes
    // through a temporary file.
    ruleFile_ = new QTemporaryFile(QDir::tempPath() + "/openhantek6xx4-XXXXXX.rules", this);
    if (!ruleFile_->open() || ruleFile_->write(ruleText()) < 0 || !ruleFile_->flush()) {
        showDialog(tr("Cannot write a temporary file: %1").arg(ruleFile_->errorString()));
        return;
    }
    const QString script = QStringLiteral("install -m 0644 \"$1\" %1 && %2").arg(RULE_PATH, APPLY);
    process_ = new QProcess(this);
    connect(process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        finished(status == QProcess::NormalExit ? code : CRASHED);
    });
    process_->start(QStandardPaths::findExecutable("pkexec"), {"/bin/sh", "-c", script, "sh", ruleFile_->fileName()});
}

void UdevRuleInstaller::finished(int exitCode)
{
    const QString errors = QString::fromLocal8Bit(process_->readAllStandardError()).trimmed();
    process_->deleteLater();
    process_ = nullptr;
    ruleFile_->deleteLater();
    ruleFile_ = nullptr;
    if (exitCode == 0) {
        QMessageBox::information(window_, tr("USB access"),
                                 tr("The udev rule is installed in %1; the scope connects in a moment.")
                                     .arg(QString::fromLatin1(RULE_PATH)));
        return;
    }
    if (exitCode == PKEXEC_DISMISSED)
        return;
    showDialog(exitCode == PKEXEC_NOT_AUTHORIZED ? tr("Installing was not authorized.")
                                                 : tr("Installing failed: %1").arg(errors));
}
