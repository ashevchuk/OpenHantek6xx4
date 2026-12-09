// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"

#include "acquisition.h"
#include "calibrationwizard.h"
#include "decodedocks.h"
#include "decodeworker.h"
#include "docks.h"
#include "format.h"
#include "generator.h"
#include "generatordock.h"
#include "recorderdock.h"
#include "scopewidget.h"
#include "settingsmodel.h"
#include "udevrule.h"

#include "framefile.h"
#include "settingsstore.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QToolButton>
#include <QStandardPaths>
#include <QLabel>
#include <QStatusBar>
#include <QToolBar>

#include <algorithm>

namespace {

constexpr qint64 RATE_INTERVAL_MS = 1000;
constexpr qint64 MEASUREMENT_INTERVAL_MS = 200; // slow enough to read the numbers
constexpr int AUTOSET_MESSAGE_MS = 5000;
constexpr int FILE_MESSAGE_MS = 5000;
constexpr const char *PROJECT_URL = "https://github.com/ashevchuk/OpenHantek6xx4";
constexpr long MIN_ARBITRARY_SAMPLES = 2;

} // namespace

MainWindow::MainWindow(Acquisition *acquisition, SettingsModel *model, GeneratorController *generator,
                       QWidget *parent)
    : QMainWindow(parent), acquisition_(acquisition), model_(model), generator_(generator)
{
    setWindowTitle("OpenHantek6xx4");
    scope_ = new ScopeWidget(model_, this);
    setCentralWidget(scope_);
    auto docks = addDocks(this, model_, generator_);
    auto *udevRule = new UdevRuleInstaller(this);
    connect(acquisition_, &Acquisition::deviceAccessDenied, udevRule, &UdevRuleInstaller::offer);
    connect(docks.generator, &GeneratorDock::arbitraryFromFrame, this, &MainWindow::arbitraryFromFrame);
    connect(docks.generator, &GeneratorDock::arbitraryFromReference, this, &MainWindow::arbitraryFromReference);
    measurements_ = docks.measurements;
    cursors_ = docks.cursors;
    recorder_ = docks.recorder;
    decoded_ = docks.decoded;
    decodeWorker_ = new DecodeWorker(this);
    connect(decodeWorker_, &DecodeWorker::decoded, this, &MainWindow::showDecoded);
    decodeWorker_->start();
    decodedTableTimer_.start();
    measurementTimer_.start();

    auto *fileToolbar = addToolBar(tr("File"));
    fileToolbar->setObjectName("fileToolbar");
    auto *openAction = fileToolbar->addAction(tr("Open…"));
    openAction->setShortcut(QKeySequence::Open);
    openAction->setToolTip(tr("Show a saved frame; acquisition stops (Ctrl+O)"));
    connect(openAction, &QAction::triggered, this, &MainWindow::openFrame);
    auto *saveAction = fileToolbar->addAction(tr("Save…"));
    saveAction->setShortcut(QKeySequence::Save);
    saveAction->setToolTip(tr("Save the frame on screen with its settings (Ctrl+S)"));
    connect(saveAction, &QAction::triggered, this, &MainWindow::saveFrame);
    auto *csvAction = fileToolbar->addAction(tr("Export CSV…"));
    csvAction->setShortcut(Qt::CTRL | Qt::Key_E);
    csvAction->setToolTip(tr("Write the frame on screen as volts per channel against time (Ctrl+E)"));
    connect(csvAction, &QAction::triggered, this, &MainWindow::exportFrameCsv);
    auto *imageAction = fileToolbar->addAction(tr("Export image…"));
    imageAction->setShortcut(Qt::CTRL | Qt::Key_I);
    imageAction->setToolTip(tr("Write the screen with its labels as PNG or SVG (Ctrl+I)"));
    connect(imageAction, &QAction::triggered, this, &MainWindow::exportImage);
    auto *calibrationAction = fileToolbar->addAction(tr("Calibration…"));
    calibrationAction->setToolTip(tr("Zero-offset calibration of the device, with EEPROM backup and restore"));
    connect(calibrationAction, &QAction::triggered, this, [this] {
        CalibrationWizard wizard(acquisition_, this);
        wizard.exec();
    });

    auto *referenceButton = new QToolButton;
    referenceButton->setText(tr("REF"));
    referenceButton->setToolTip(tr("A reference trace behind the channels: a copy of a channel as it is on "
                                   "screen, or from a frame file"));
    referenceButton->setPopupMode(QToolButton::InstantPopup);
    auto *referenceMenu = new QMenu(referenceButton);
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        connect(referenceMenu->addAction(tr("From CH%1 on screen").arg(ch + 1)), &QAction::triggered, this,
                [this, ch] { setReferenceFromScreen(ch); });
    connect(referenceMenu->addAction(tr("From frame file…")), &QAction::triggered, this,
            &MainWindow::setReferenceFromFile);
    referenceMenu->addSeparator();
    connect(referenceMenu->addAction(tr("Clear")), &QAction::triggered, this,
            [this] { setReference({}, QString()); });
    referenceButton->setMenu(referenceMenu);
    fileToolbar->addWidget(referenceButton);
    auto *aboutAction = fileToolbar->addAction(tr("About"));
    aboutAction->setToolTip(tr("Version and licence"));
    connect(aboutAction, &QAction::triggered, this, [this] {
        QMessageBox::about(this, tr("About OpenHantek6xx4"),
                           tr("<b>OpenHantek6xx4 %1</b><p>Oscilloscope application for the Hantek 6254BD.</p>"
                              "<p>GPL-3.0-or-later<br><a href=\"%2\">%2</a></p><p>Qt %3</p>")
                               .arg(QApplication::applicationVersion(), QString::fromLatin1(PROJECT_URL), qVersion()));
    });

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
    auto *labelsAction = toolbar->addAction(tr("Labels"));
    labelsAction->setCheckable(true);
    labelsAction->setChecked(model_->labels());
    labelsAction->setShortcut(Qt::Key_L);
    labelsAction->setToolTip(tr("Show the settings of the frame on screen under it (L)"));
    connect(labelsAction, &QAction::toggled, model_, &SettingsModel::setLabels);
    connect(model_, &SettingsModel::labelsChanged, labelsAction, &QAction::setChecked);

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
        showStoppedFrame();
    });

    connect(acquisition_, &Acquisition::autosetFinished, this, &MainWindow::applyAutoset);
    connect(recorder_, &RecorderDock::playbackOpened, this, [this] {
        runAction_->setChecked(false);
        showingFile_ = true;
    });
    connect(recorder_, &RecorderDock::frameSelected, this, &MainWindow::showRecordedFrame);
    connect(model_, &SettingsModel::changed, this, [this] {
        acquisition_->setSettings(model_->scope());
        reanalyseStoppedFrame();
    });
    fileDirectory_ = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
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
    if (running && showingFile_) {
        showingFile_ = false;
        statusBar()->clearMessage();
    }
    if (running)
        recorder_->pausePlayback();
    acquisition_->setRunning(running);
    updateRunAction();
    if (!running)
        showStoppedFrame();
}

void MainWindow::showDecoded()
{
    auto d = decodeWorker_->takeResult();
    // A late result after decoding was turned off is not shown.
    if (!d || !shown_ || shown_->settings.decode.protocol.empty()
        || shown_->settings.format != processing::DisplayFormat::YT)
        return;
    scope_->showDecoded(true, d->rows, d->annotations, d->x0, d->dx, d->error);
    if (!runAction_->isChecked() || decodedTableTimer_.elapsed() >= MEASUREMENT_INTERVAL_MS) {
        decodedTableTimer_.restart();
        decoded_->showAnnotations(d->rows, d->annotations, d->sampleRate, d->triggerIndex);
    }
}

// While running, measurements and decoded tables follow the frames at most
// every MEASUREMENT_INTERVAL_MS; once stopped they show the frame on screen.
void MainWindow::showStoppedFrame()
{
    if (shown_)
        showFrame(shown_, true);
}

void MainWindow::single()
{
    model_->edit([](processing::ScopeSettings &s) { s.sweep = processing::Sweep::Single; });
    QSignalBlocker block(runAction_);
    runAction_->setChecked(true);
    setRunning(true);
}

void MainWindow::updateRunAction()
{
    runAction_->setText(runAction_->isChecked() ? tr("Stop") : tr("Run"));
}

namespace {

// What a frame file keeps of a frame on screen, stamped with the time now.
storage::FrameFile frameFile(const Acquired &a)
{
    storage::FrameFile file;
    file.frame = a.frame;
    file.settings = a.settings;
    file.serial = QString::fromStdString(a.device.serial);
    file.fpgaVersion = a.device.fpga_version;
    file.pcbVersion = QString::fromStdString(a.device.pcb_version);
    file.offsetsCalibrated = a.offsetsCalibrated;
    file.time = QDateTime::currentDateTime();
    return file;
}

} // namespace

void MainWindow::showAcquired()
{
    auto latest = acquisition_->takeLatest();
    // A frame that was under way when a file was opened does not replace it.
    if (!latest || showingFile_)
        return;
    showFrame(latest, false);
    if (recorder_->recording())
        recorder_->addFrame(frameFile(*latest));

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

// A stopped frame follows the display settings (view offset, spectrum and
// its scales, ...); its samples and their volts stay those of the capture.
void MainWindow::reanalyseStoppedFrame()
{
    if (!shown_ || runAction_->isChecked())
        return;
    auto s = shown_->settings.with_display(model_->scope());
    if (scopeSettingsToMap(s) == scopeSettingsToMap(shown_->settings))
        return;
    auto a = analyse(shown_->frame, s, stoppedAnalyzer_);
    a->device = shown_->device;
    a->offsetsCalibrated = shown_->offsetsCalibrated;
    showFrame(a, true);
}

void MainWindow::showFrame(const std::shared_ptr<const Acquired> &a, bool measurementsNow)
{
    shown_ = a;
    scope_->showTraces(a->traces, a->spectrumTraces, a->mathTrace, a->xyTrace, a->cursorScales[processing::MARKERS]);
    showRecord(*a);
    scope_->showLabels(a->settings, a->frame.sample_rate);
    if (!a->settings.decode.protocol.empty() && a->settings.format == processing::DisplayFormat::YT) {
        decodeWorker_->request(a);
    } else {
        scope_->showDecoded(false, {}, {}, 0, 0, {});
        decoded_->showAnnotations({}, {}, 0, 0);
    }
    cursors_->showScales(a->cursorScales);
    if (measurementsNow || measurementTimer_.elapsed() >= MEASUREMENT_INTERVAL_MS) {
        measurementTimer_.restart();
        measurements_->showMeasurements(a->measurements, a->mathMeasurements, a->settings.math.operation);
    }
}

void MainWindow::setReference(const processing::Trace &trace, const QString &description, std::vector<double> volts,
                              double rate)
{
    referenceVolts_ = std::move(volts);
    referenceRate_ = rate;
    scope_->setReference(trace, description);
    statusBar()->showMessage(description.isEmpty() ? tr("Reference cleared") : tr("Reference: %1").arg(description),
                             FILE_MESSAGE_MS);
}

namespace {

// Volts of a channel's samples on screen, as drawn (probe and inversion).
std::vector<double> voltsOnScreen(const Acquired &a, int channel)
{
    auto volts = processing::volts(a.frame, channel, a.settings.signed_probe(channel));
    if (volts.empty() || a.window.roll)
        return volts;
    auto [first, last] = processing::samplesBetween(a.frame, long(volts.size()), a.window, -processing::DIVS_TIME / 2,
                                                    processing::DIVS_TIME / 2);
    return {volts.begin() + first, volts.begin() + last + 1};
}

// The scale a channel was captured with, for the reference's description.
QString scaleText(const processing::ScopeSettings &s, int channel)
{
    QString time = s.sample_rate > 0 ? QObject::tr("record over the screen")
                                     : siFormat(s.timebase_seconds(), "s", 3) + QObject::tr("/div");
    return QObject::tr("CH%1, %2/div, %3").arg(channel + 1).arg(siFormat(s.volts_per_div(channel), "V", 3), time);
}

} // namespace

void MainWindow::setReferenceFromScreen(int channel)
{
    if (!shown_ || shown_->traces[channel].empty()) {
        statusBar()->showMessage(tr("CH%1 has no trace on screen").arg(channel + 1), FILE_MESSAGE_MS);
        return;
    }
    setReference(shown_->traces[channel], scaleText(shown_->settings, channel), voltsOnScreen(*shown_, channel),
                 shown_->frame.sample_rate);
}

void MainWindow::setReferenceFromFile()
{
    QString path = QFileDialog::getOpenFileName(this, tr("Reference from frame file"), fileDirectory_,
                                                tr("OpenHantek6xx4 frames (*.%1)").arg(storage::FRAME_FILE_SUFFIX));
    if (path.isEmpty())
        return;
    fileDirectory_ = QFileInfo(path).absolutePath();
    storage::FrameFile file;
    try {
        file = storage::loadFrameFile(path);
    } catch (const std::exception &e) {
        QMessageBox::warning(this, tr("Reference from frame file"), QString::fromUtf8(e.what()));
        return;
    }
    QStringList channels;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        if (!file.frame.codes[ch].empty())
            channels << tr("CH%1").arg(ch + 1);
    if (channels.isEmpty())
        return;
    QString chosen = channels.first();
    if (channels.size() > 1) {
        bool ok = false;
        chosen = QInputDialog::getItem(this, tr("Reference from frame file"), tr("Channel"), channels, 0, false, &ok);
        if (!ok)
            return;
    }
    const int channel = chosen.mid(2).toInt() - 1;
    auto a = analyse(std::move(file.frame), file.settings, stoppedAnalyzer_);
    setReference(a->traces[channel], QFileInfo(path).fileName() + ", " + scaleText(file.settings, channel),
                 voltsOnScreen(*a, channel), a->frame.sample_rate);
}

void MainWindow::arbitraryFromFrame(int channel)
{
    if (!shown_ || shown_->frame.codes[channel].empty() || shown_->window.roll) {
        statusBar()->showMessage(tr("CH%1 has no triggered frame on screen").arg(channel + 1), FILE_MESSAGE_MS);
        return;
    }
    const auto &markers = model_->cursor(processing::MARKERS).x;
    const auto &codes = shown_->frame.codes[channel];
    auto [first, last] = processing::samplesBetween(shown_->frame, long(codes.size()), shown_->window, markers[0],
                                                    markers[1]);
    if (last - first + 1 < MIN_ARBITRARY_SAMPLES) {
        statusBar()->showMessage(tr("Fewer than %1 samples of CH%2 between the markers")
                                     .arg(MIN_ARBITRARY_SAMPLES)
                                     .arg(channel + 1),
                                 FILE_MESSAGE_MS);
        return;
    }
    auto volts = processing::volts(shown_->frame, channel, shown_->settings.signed_probe(channel));
    std::vector<double> period(volts.begin() + first, volts.begin() + last + 1);
    const double frequency = shown_->frame.sample_rate / double(period.size());
    generator_->setArbitrary({processing::arbitraryValues(period),
                              tr("CH%1 between the markers").arg(channel + 1).toStdString()},
                             frequency);
}

void MainWindow::arbitraryFromReference()
{
    if (referenceVolts_.size() < MIN_ARBITRARY_SAMPLES || !(referenceRate_ > 0)) {
        statusBar()->showMessage(tr("No reference trace"), FILE_MESSAGE_MS);
        return;
    }
    generator_->setArbitrary({processing::arbitraryValues(referenceVolts_), tr("the reference").toStdString()},
                             referenceRate_ / double(referenceVolts_.size()));
}

// The overview of the record on screen; a view offset beyond the record
// (after a shorter record or a slower timebase) is pulled back into it.
void MainWindow::showRecord(const Acquired &a)
{
    if (a.window.roll)
        return;
    long n = 0;
    for (const auto &codes : a.frame.codes)
        n = std::max(n, long(codes.size()));
    if (n == 0)
        return;
    auto extent = processing::recordExtent(n, a.frame.settings.depth, a.frame.settings.trigger_position,
                                           a.frame.sample_rate, a.window);
    scope_->showRecord(extent, processing::DIVS_TIME * (a.window.trigger_fraction - 0.5));
    auto [lo, hi] = processing::offsetLimits(extent);
    double offset = model_->scope().view_offset;
    if (offset < lo || offset > hi)
        model_->edit([&](processing::ScopeSettings &s) { s.view_offset = std::clamp(offset, lo, hi); });
}

QString MainWindow::chooseSavePath(const QString &title, const QString &filter, const QString &suffix)
{
    QString name = QDateTime::currentDateTime().toString("'frame-'yyyyMMdd-HHmmss.") + suffix;
    QString path = QFileDialog::getSaveFileName(this, title, QDir(fileDirectory_).filePath(name), filter);
    if (path.isEmpty())
        return path;
    if (QFileInfo(path).suffix().isEmpty())
        path += '.' + suffix;
    fileDirectory_ = QFileInfo(path).absolutePath();
    return path;
}

void MainWindow::saveFrame()
{
    if (!shown_) {
        statusBar()->showMessage(tr("No frame to save yet"), FILE_MESSAGE_MS);
        return;
    }
    // The frame stays the same while the dialog is open.
    auto frame = shown_;
    QString path = chooseSavePath(tr("Save frame"), tr("OpenHantek6xx4 frames (*.%1)").arg(storage::FRAME_FILE_SUFFIX),
                                  storage::FRAME_FILE_SUFFIX);
    if (path.isEmpty())
        return;
    try {
        storage::saveFrameFile(path, frameFile(*frame));
        statusBar()->showMessage(tr("Saved %1").arg(path), FILE_MESSAGE_MS);
    } catch (const std::exception &e) {
        QMessageBox::warning(this, tr("Save frame"), QString::fromUtf8(e.what()));
    }
}

void MainWindow::exportFrameCsv()
{
    if (!shown_) {
        statusBar()->showMessage(tr("No frame to export yet"), FILE_MESSAGE_MS);
        return;
    }
    auto frame = shown_;
    QString path = chooseSavePath(tr("Export CSV"), tr("CSV files (*.csv)"), "csv");
    if (path.isEmpty())
        return;
    try {
        storage::exportCsv(path, frame->frame, frame->settings);
        statusBar()->showMessage(tr("Exported %1").arg(path), FILE_MESSAGE_MS);
    } catch (const std::exception &e) {
        QMessageBox::warning(this, tr("Export CSV"), QString::fromUtf8(e.what()));
    }
}

void MainWindow::exportImage()
{
    QString name = QDateTime::currentDateTime().toString("'screen-'yyyyMMdd-HHmmss.'png'");
    const QString png = tr("PNG images (*.png)"), svg = tr("SVG drawings (*.svg)");
    QString filter;
    QString path = QFileDialog::getSaveFileName(this, tr("Export image"), QDir(fileDirectory_).filePath(name),
                                                png + ";;" + svg, &filter);
    if (path.isEmpty())
        return;
    QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix != "png" && suffix != "svg")
        path += filter == svg ? ".svg" : ".png";
    fileDirectory_ = QFileInfo(path).absolutePath();
    try {
        scope_->exportImage(path);
        statusBar()->showMessage(tr("Exported %1").arg(path), FILE_MESSAGE_MS);
    } catch (const std::exception &e) {
        QMessageBox::warning(this, tr("Export image"), QString::fromUtf8(e.what()));
    }
}

void MainWindow::openFrame()
{
    QString path = QFileDialog::getOpenFileName(this, tr("Open frame"), fileDirectory_,
                                                tr("OpenHantek6xx4 frames (*.%1)").arg(storage::FRAME_FILE_SUFFIX));
    if (path.isEmpty())
        return;
    fileDirectory_ = QFileInfo(path).absolutePath();
    storage::FrameFile file;
    try {
        file = storage::loadFrameFile(path);
    } catch (const std::exception &e) {
        QMessageBox::warning(this, tr("Open frame"), QString::fromUtf8(e.what()));
        return;
    }
    // The file's settings become the current ones, so that the sliders,
    // readouts and a later Run match the frame.
    runAction_->setChecked(false);
    showingFile_ = true;
    shown_.reset(); // not to be re-analysed with the file's settings
    model_->edit([&](processing::ScopeSettings &s) { s = file.settings; });
    auto a = analyse(std::move(file.frame), file.settings, stoppedAnalyzer_);
    a->device.serial = file.serial.toStdString();
    a->device.fpga_version = uint16_t(file.fpgaVersion);
    a->device.pcb_version = file.pcbVersion.toStdString();
    a->offsetsCalibrated = file.offsetsCalibrated;
    showFrame(a, true);
    statusBar()->showMessage(tr("Frame from %1 (%2, device %3%4)")
                                 .arg(QFileInfo(path).fileName(),
                                      QLocale().toString(file.time.toLocalTime(), QLocale::ShortFormat), file.serial,
                                      file.offsetsCalibrated ? QString() : tr(", offsets uncalibrated")));
}

void MainWindow::showRecordedFrame(const QString &path, int number, int count)
{
    storage::FrameFile file;
    try {
        file = storage::loadFrameFile(path);
    } catch (const std::exception &e) {
        recorder_->pausePlayback();
        QMessageBox::warning(this, tr("Recording"), QString::fromUtf8(e.what()));
        return;
    }
    auto settings = file.settings.with_display(model_->scope());
    shown_.reset(); // not to be re-analysed while the settings change
    if (!settings.sameDeviceSettings(model_->scope()))
        model_->edit([&](processing::ScopeSettings &s) { s = settings; });
    auto a = analyse(std::move(file.frame), settings, stoppedAnalyzer_);
    a->device.serial = file.serial.toStdString();
    a->device.fpga_version = uint16_t(file.fpgaVersion);
    a->device.pcb_version = file.pcbVersion.toStdString();
    a->offsetsCalibrated = file.offsetsCalibrated;
    showFrame(a, true);
    statusBar()->showMessage(tr("Recorded frame %1 of %2 (%3, %4)")
                                 .arg(number)
                                 .arg(count)
                                 .arg(QFileInfo(path).fileName(),
                                      QLocale().toString(file.time.toLocalTime(), QLocale::LongFormat)));
}
