// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"

#include "acquisition.h"
#include "scopeview.h"

#include <QAction>
#include <QLabel>
#include <QStatusBar>
#include <QToolBar>

#include <algorithm>

namespace {

constexpr qint64 RATE_INTERVAL_MS = 1000;

QString siValue(double value, const QString &unit)
{
    const char *prefixes[] = {"", "k", "M", "G"};
    int i = 0;
    while (value >= 1000 && i < 3) {
        value /= 1000;
        i++;
    }
    return QStringLiteral("%1 %2%3").arg(value, 0, 'g', 4).arg(prefixes[i]).arg(unit);
}

} // namespace

MainWindow::MainWindow(Acquisition *acquisition, const processing::ScopeSettings &settings, QWidget *parent)
    : QMainWindow(parent), acquisition_(acquisition), settings_(settings)
{
    setWindowTitle("OpenHantek6xx4");
    view_ = new ScopeView(this);
    setCentralWidget(view_);

    auto *toolbar = addToolBar(tr("Acquisition"));
    toolbar->setObjectName("acquisitionToolbar");
    runAction_ = toolbar->addAction(tr("Stop"));
    runAction_->setCheckable(true);
    runAction_->setChecked(true);
    runAction_->setShortcut(Qt::Key_Space);
    connect(runAction_, &QAction::toggled, this, &MainWindow::setRunning);
    auto *singleAction = toolbar->addAction(tr("Single"));
    connect(singleAction, &QAction::triggered, this, &MainWindow::single);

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

    acquisition_->setSettings(settings_);
    rateTimer_.start();
    resize(1024, 700);
}

void MainWindow::setRunning(bool running)
{
    acquisition_->setRunning(running);
    updateRunAction();
}

void MainWindow::single()
{
    settings_.sweep = processing::Sweep::Single;
    acquisition_->setSettings(settings_);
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
    view_->showTraces(latest->traces);

    framesInSecond_++;
    if (rateTimer_.elapsed() >= RATE_INTERVAL_MS) {
        framesPerSecond_ = framesInSecond_ * 1000.0 / double(rateTimer_.restart());
        framesInSecond_ = 0;
    }
    size_t samples = 0;
    for (const auto &codes : latest->frame.codes)
        samples = std::max(samples, codes.size());
    rateLabel_->setText(tr("%1/s per channel, %2 samples, %3 frames/s")
                            .arg(siValue(latest->frame.sample_rate, "Sa"))
                            .arg(samples)
                            .arg(framesPerSecond_, 0, 'f', 1));
}
