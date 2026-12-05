// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"

#include "acquisition.h"
#include "docks.h"
#include "format.h"
#include "scopewidget.h"
#include "settingsmodel.h"

#include <QAction>
#include <QLabel>
#include <QStatusBar>
#include <QToolBar>

#include <algorithm>

namespace {

constexpr qint64 RATE_INTERVAL_MS = 1000;
constexpr qint64 MEASUREMENT_INTERVAL_MS = 200; // slow enough to read the numbers
constexpr int AUTOSET_MESSAGE_MS = 5000;

} // namespace

MainWindow::MainWindow(Acquisition *acquisition, SettingsModel *model, QWidget *parent)
    : QMainWindow(parent), acquisition_(acquisition), model_(model)
{
    setWindowTitle("OpenHantek6xx4");
    scope_ = new ScopeWidget(model_, this);
    setCentralWidget(scope_);
    auto docks = addDocks(this, model_);
    measurements_ = docks.measurements;
    cursors_ = docks.cursors;
    measurementTimer_.start();

    auto *toolbar = addToolBar(tr("Acquisition"));
    toolbar->setObjectName("acquisitionToolbar");
    runAction_ = toolbar->addAction(tr("Stop"));
    runAction_->setCheckable(true);
    runAction_->setChecked(true);
    runAction_->setShortcut(Qt::Key_Space);
    connect(runAction_, &QAction::toggled, this, &MainWindow::setRunning);
    auto *singleAction = toolbar->addAction(tr("Single"));
    connect(singleAction, &QAction::triggered, this, &MainWindow::single);
    auto *autosetAction = toolbar->addAction(tr("Autoset"));
    autosetAction->setToolTip(tr("Choose V/div, position, timebase and trigger for the signals"));
    connect(autosetAction, &QAction::triggered, this, [this] {
        statusBar()->showMessage(tr("Autoset…"));
        acquisition_->requestAutoset(model_->scope());
    });
    auto *zoomAction = toolbar->addAction(tr("Zoom"));
    zoomAction->setCheckable(true);
    zoomAction->setChecked(model_->zoom());
    zoomAction->setShortcut(Qt::Key_Z);
    zoomAction->setToolTip(tr("Show the range between the markers 1 and 2 magnified (Z)"));
    connect(zoomAction, &QAction::toggled, model_, &SettingsModel::setZoom);
    connect(model_, &SettingsModel::zoomChanged, zoomAction, &QAction::setChecked);

    auto *quitAction = new QAction(tr("Quit"), this);
    quitAction->setShortcut(QKeySequence::Quit);
    connect(quitAction, &QAction::triggered, this, &QWidget::close);
    addAction(quitAction);

    deviceLabel_ = new QLabel(tr("Searching for the device…"));
    stateLabel_ = new QLabel;
    rateLabel_ = new QLabel;
    statusBar()->addWidget(deviceLabel_, 1);
    statusBar()->addPermanentWidget(stateLabel_);
    statusBar()->addPermanentWidget(rateLabel_);

    connect(acquisition_, &Acquisition::acquired, this, &MainWindow::showAcquired);
    connect(acquisition_, &Acquisition::connected, deviceLabel_, &QLabel::setText);
    connect(acquisition_, &Acquisition::disconnected, this,
            [this](const QString &reason) { deviceLabel_->setText(tr("Device lost: %1").arg(reason)); });
    connect(acquisition_, &Acquisition::stateChanged, stateLabel_, &QLabel::setText);
    connect(acquisition_, &Acquisition::stoppedBySingle, this, [this] {
        QSignalBlocker block(runAction_);
        runAction_->setChecked(false);
        updateRunAction();
    });

    connect(acquisition_, &Acquisition::autosetFinished, this, &MainWindow::applyAutoset);
    connect(model_, &SettingsModel::changed, this, [this] { acquisition_->setSettings(model_->scope()); });
    acquisition_->setSettings(model_->scope());
    rateTimer_.start();
    resize(1280, 800);
}

void MainWindow::applyAutoset(const processing::ScopeSettings &result, processing::AutosetOutcome outcome)
{
    model_->edit([&](processing::ScopeSettings &s) { s = result; });
    QString message;
    switch (outcome) {
    case processing::AutosetOutcome::Done:
        message = tr("Autoset done");
        break;
    case processing::AutosetOutcome::NoPeriodicSignal:
        message = tr("Autoset: no periodic signal, the timebase is unchanged");
        break;
    case processing::AutosetOutcome::NoSignal:
        message = tr("Autoset: no signal found, nothing changed");
        break;
    }
    statusBar()->showMessage(message, AUTOSET_MESSAGE_MS);
    if (!runAction_->isChecked())
        runAction_->setChecked(true); // autoset shows the result running
}

void MainWindow::setRunning(bool running)
{
    acquisition_->setRunning(running);
    updateRunAction();
}

void MainWindow::single()
{
    model_->edit([](processing::ScopeSettings &s) { s.sweep = processing::Sweep::Single; });
    QSignalBlocker block(runAction_);
    runAction_->setChecked(true);
    acquisition_->setRunning(true);
    updateRunAction();
}

void MainWindow::updateRunAction()
{
    runAction_->setText(runAction_->isChecked() ? tr("Stop") : tr("Run"));
}

void MainWindow::showAcquired()
{
    auto latest = acquisition_->takeLatest();
    if (!latest)
        return;
    scope_->showTraces(latest->traces, latest->spectrumTraces, latest->cursorScales[processing::MARKERS]);
    cursors_->showScales(latest->cursorScales);
    if (measurementTimer_.elapsed() >= MEASUREMENT_INTERVAL_MS) {
        measurementTimer_.restart();
        measurements_->showMeasurements(latest->measurements);
    }

    framesInSecond_++;
    if (rateTimer_.elapsed() >= RATE_INTERVAL_MS) {
        framesPerSecond_ = framesInSecond_ * 1000.0 / double(rateTimer_.restart());
        framesInSecond_ = 0;
    }
    size_t samples = 0;
    for (const auto &codes : latest->frame.codes)
        samples = std::max(samples, codes.size());
    rateLabel_->setText(tr("%1/s per channel, %2 samples, %3 frames/s")
                            .arg(siFormat(latest->frame.sample_rate, "Sa"))
                            .arg(samples)
                            .arg(framesPerSecond_, 0, 'f', 1));
}
