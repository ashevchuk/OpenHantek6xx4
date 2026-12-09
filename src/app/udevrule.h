// SPDX-License-Identifier: GPL-3.0-or-later
//
// The udev rule that lets the user of the desktop session open the device.
// When the device is plugged in but cannot be opened, one dialog offers both
// ways: installing the rule with pkexec, or the commands to type by hand.

#pragma once

#include <QObject>

class QProcess;
class QTemporaryFile;
class QWidget;

class UdevRuleInstaller : public QObject {
    Q_OBJECT

public:
    explicit UdevRuleInstaller(QWidget *window);

    // Shows the dialog once per run; later calls do nothing.
    void offer();

private:
    // error: why an installation failed, shown above the choices; empty at first.
    void showDialog(const QString &error);
    void install();
    void finished(int exitCode);

    QWidget *window_;
    bool offered_ = false;
    QTemporaryFile *ruleFile_ = nullptr;
    QProcess *process_ = nullptr;
};
