// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "processing/scopesettings.h"

#include <QElapsedTimer>
#include <QMainWindow>

class Acquisition;
class QAction;
class QLabel;
class ScopeView;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    MainWindow(Acquisition *acquisition, const processing::ScopeSettings &settings, QWidget *parent = nullptr);

    const processing::ScopeSettings &settings() const { return settings_; }

private:
    void showAcquired();
    void setRunning(bool running);
    void single();
    void updateRunAction();

    Acquisition *acquisition_;
    processing::ScopeSettings settings_;
    ScopeView *view_;
    QAction *runAction_;
    QLabel *deviceLabel_;
    QLabel *stateLabel_;
    QLabel *rateLabel_;
    QElapsedTimer rateTimer_;
    int framesInSecond_ = 0;
    double framesPerSecond_ = 0;
};
