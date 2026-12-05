// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "processing/autoset.h"

#include <QElapsedTimer>
#include <QMainWindow>

class Acquisition;
class CursorDock;
class MeasurementsDock;
class QAction;
class QLabel;
class ScopeWidget;
class SettingsModel;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    MainWindow(Acquisition *acquisition, SettingsModel *model, QWidget *parent = nullptr);

private:
    void showAcquired();
    void applyAutoset(const processing::ScopeSettings &result, processing::AutosetOutcome outcome);
    void setRunning(bool running);
    void single();
    void updateRunAction();

    Acquisition *acquisition_;
    SettingsModel *model_;
    ScopeWidget *scope_;
    MeasurementsDock *measurements_;
    CursorDock *cursors_;
    QElapsedTimer measurementTimer_;
    QAction *runAction_;
    QLabel *deviceLabel_;
    QLabel *stateLabel_;
    QLabel *rateLabel_;
    QElapsedTimer rateTimer_;
    int framesInSecond_ = 0;
    double framesPerSecond_ = 0;
};
