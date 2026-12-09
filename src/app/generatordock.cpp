// SPDX-License-Identifier: GPL-3.0-or-later

#include "generatordock.h"

#include "generator.h"

#include <h6xx4/protocol.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTimer>

namespace dds = h6xx4::dds;
using processing::GeneratorMode;
using processing::GeneratorSettings;
using processing::Modulation;

namespace {

constexpr int SWEEP_DISPLAY_MS = 250;
constexpr double MAX_VOLTS = dds::FULL_SCALE_MV / 1000.0;
constexpr int MAX_CYCLES = 65536;
constexpr int MAX_SWEEP_STEPS = 10000;
constexpr dds::ShapeKind SHAPES[] = {dds::ShapeKind::Sine,     dds::ShapeKind::Square,   dds::ShapeKind::Ramp,
                                     dds::ShapeKind::Trapezoid, dds::ShapeKind::Exponent, dds::ShapeKind::Noise,
                                     dds::ShapeKind::Gauss};

QDoubleSpinBox *spinBox(double low, double high, double step, int decimals, const QString &suffix)
{
    auto *box = new QDoubleSpinBox;
    box->setRange(low, high);
    box->setSingleStep(step);
    box->setDecimals(decimals);
    box->setSuffix(suffix);
    box->setKeyboardTracking(false);
    return box;
}

QWidget *row(std::initializer_list<QWidget *> widgets)
{
    auto *w = new QWidget;
    auto *layout = new QHBoxLayout(w);
    layout->setContentsMargins(0, 0, 0, 0);
    for (auto *x : widgets)
        layout->addWidget(x);
    return w;
}

QString shapeLabel(dds::ShapeKind k)
{
    switch (k) {
    case dds::ShapeKind::Sine: return QObject::tr("Sine");
    case dds::ShapeKind::Square: return QObject::tr("Square");
    case dds::ShapeKind::Ramp: return QObject::tr("Ramp");
    case dds::ShapeKind::Trapezoid: return QObject::tr("Trapezoid");
    case dds::ShapeKind::Exponent: return QObject::tr("Exponent");
    case dds::ShapeKind::Noise: return QObject::tr("Noise (uniform)");
    case dds::ShapeKind::Gauss: return QObject::tr("Noise (gauss)");
    }
    return {};
}

} // namespace

GeneratorDock::GeneratorDock(GeneratorController *generator, QWidget *parent)
    : QDockWidget(tr("Generator"), parent), generator_(generator)
{
    setObjectName("generatorDock");
    form_ = new QFormLayout;
    output_ = new QCheckBox(tr("On"));
    output_->setToolTip(tr("Generator output (DDS); switched off whenever the scope connects"));
    form_->addRow(tr("Output"), output_);
    status_ = new QLabel;
    status_->setWordWrap(true);
    form_->addRow(status_);
    mode_ = new QComboBox;
    mode_->addItem(tr("Shape"));
    mode_->addItem(tr("Arbitrary"));
    form_->addRow(tr("Mode"), mode_);
    frequency_ = spinBox(0.001, dds::MAX_FREQUENCY, 100, 3, tr(" Hz"));
    frequency_->setToolTip(tr("Output frequency; in the arbitrary mode the waveform's repetition rate, approximate "
                              "below 200 kHz (the sample clock divides 200 MHz by an integer)"));
    form_->addRow(tr("Frequency"), frequency_);

    shape_ = new QComboBox;
    for (auto k : SHAPES)
        shape_->addItem(shapeLabel(k), int(k));
    form_->addRow(tr("Shape"), shape_);
    amplitude_ = spinBox(0, MAX_VOLTS, 0.1, 3, tr(" V"));
    amplitude_->setToolTip(tr("Peak voltage into a high-impedance load"));
    form_->addRow(tr("Amplitude"), amplitude_);
    offset_ = spinBox(-MAX_VOLTS, MAX_VOLTS, 0.1, 3, tr(" V"));
    form_->addRow(tr("Offset"), offset_);
    phase_ = spinBox(0, 1, 0.05, 3, QString());
    phase_->setToolTip(tr("Start of the period, as a fraction of it"));
    form_->addRow(tr("Phase"), phase_);
    duty_ = spinBox(0.01, 0.99, 0.05, 3, QString());
    form_->addRow(tr("Duty"), duty_);
    rise_ = spinBox(0.001, 1, 0.05, 3, QString());
    high_ = spinBox(0, 1, 0.05, 3, QString());
    fall_ = spinBox(0.001, 1, 0.05, 3, QString());
    trapezoid_ = row({rise_, high_, fall_});
    trapezoid_->setToolTip(tr("Rise, high and fall time, as fractions of the period"));
    form_->addRow(tr("Rise/high/fall"), trapezoid_);
    exponentFalling_ = new QCheckBox(tr("Falling"));
    form_->addRow(tr("Exponent"), exponentFalling_);

    burst_ = new QCheckBox(tr("Burst"));
    cycles_ = new QSpinBox;
    cycles_->setRange(1, MAX_CYCLES);
    cycles_->setSuffix(tr(" cycles"));
    cycles_->setKeyboardTracking(false);
    trigger_ = new QPushButton(tr("Trigger"));
    trigger_->setToolTip(tr("Emit one burst"));
    burstRow_ = row({burst_, cycles_, trigger_});
    form_->addRow(tr("Burst"), burstRow_);

    modulation_ = new QComboBox;
    modulation_->addItem(tr("None"));
    modulation_->addItem(tr("AM"));
    modulation_->addItem(tr("FM"));
    form_->addRow(tr("Modulation"), modulation_);
    depth_ = spinBox(0, 1, 0.05, 3, QString());
    depth_->setToolTip(tr("The amplitude varies between 1 - depth and 1 times the set amplitude"));
    form_->addRow(tr("Depth"), depth_);
    deviation_ = spinBox(0, dds::MAX_FREQUENCY, 100, 3, tr(" Hz"));
    deviation_->setToolTip(tr("Below 32 times the modulation frequency"));
    form_->addRow(tr("Deviation"), deviation_);
    modFrequency_ = spinBox(0.001, dds::MAX_FREQUENCY, 10, 3, tr(" Hz"));
    form_->addRow(tr("Mod. frequency"), modFrequency_);
    modSource_ = new QComboBox;
    modSource_->addItem(tr("Internal"), processing::INTERNAL_MODULATION);
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        modSource_->addItem(tr("CH%1 input").arg(ch + 1), ch);
    modSource_->setToolTip(tr("Modulate with the internal oscillator or with the signal at a scope input"));
    form_->addRow(tr("Mod. source"), modSource_);
    modulationWarning_ = new QLabel;
    modulationWarning_->setWordWrap(true);
    form_->addRow(modulationWarning_);

    sweep_ = new QCheckBox(tr("Sweep"));
    sweepLog_ = new QCheckBox(tr("Logarithmic"));
    sweepAt_ = new QLabel;
    sweepRow_ = row({sweep_, sweepLog_, sweepAt_});
    form_->addRow(tr("Sweep"), sweepRow_);
    sweepStart_ = spinBox(0.001, dds::MAX_FREQUENCY, 100, 3, tr(" Hz"));
    form_->addRow(tr("Start"), sweepStart_);
    sweepStop_ = spinBox(0.001, dds::MAX_FREQUENCY, 100, 3, tr(" Hz"));
    form_->addRow(tr("Stop"), sweepStop_);
    sweepSteps_ = new QSpinBox;
    sweepSteps_->setRange(1, MAX_SWEEP_STEPS);
    sweepSteps_->setKeyboardTracking(false);
    form_->addRow(tr("Steps"), sweepSteps_);
    sweepStepMs_ = spinBox(10, 60000, 10, 0, tr(" ms"));
    sweepStepMs_->setToolTip(tr("Time per step; the host steps the frequency, as the vendor software does"));
    form_->addRow(tr("Step time"), sweepStepMs_);

    arbitrary_ = new QLabel;
    form_->addRow(tr("Waveform"), arbitrary_);
    auto *file = new QPushButton(tr("File…"));
    file->setToolTip(tr("One period: samples in -1..1 (full scale, ±3.5 V) separated by spaces, commas or newlines"));
    auto *fromFrame = new QPushButton(tr("Screen"));
    fromFrame->setToolTip(tr("The samples of the channel between markers 1 and 2, at the frequency that repeats them "
                             "at their own pace"));
    arbitraryChannel_ = new QComboBox;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        arbitraryChannel_->addItem(tr("CH%1").arg(ch + 1));
    auto *fromReference = new QPushButton(tr("REF"));
    fromReference->setToolTip(tr("The reference trace, at the frequency that repeats it at its own pace"));
    arbitrarySources_ = row({file, fromFrame, arbitraryChannel_, fromReference});
    form_->addRow(tr("Load from"), arbitrarySources_);

    // The rows outgrow the tab shared with the trigger on small screens.
    auto *body = new QWidget;
    body->setLayout(form_);
    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(body);
    setWidget(scroll);
    sweepDisplay_ = new QTimer(this);
    sweepDisplay_->setInterval(SWEEP_DISPLAY_MS);
    connect(sweepDisplay_, &QTimer::timeout, this, &GeneratorDock::showSweepFrequency);

    auto edit = [this](auto change) { generator_->edit(change); };
    connect(output_, &QCheckBox::toggled, this, [edit](bool on) { edit([on](GeneratorSettings &s) { s.output = on; }); });
    connect(mode_, &QComboBox::currentIndexChanged, this, [edit](int i) {
        edit([i](GeneratorSettings &s) { s.mode = GeneratorMode(i); });
    });
    connect(frequency_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.frequency = v; }); });
    connect(shape_, &QComboBox::currentIndexChanged, this, [this, edit](int i) {
        auto kind = dds::ShapeKind(shape_->itemData(i).toInt());
        edit([kind](GeneratorSettings &s) { s.shape.kind = kind; });
    });
    connect(amplitude_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.amplitude = v; }); });
    connect(offset_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.offset = v; }); });
    connect(phase_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.shape.phase = v; }); });
    connect(duty_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.shape.duty = v; }); });
    connect(rise_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.shape.rise = v; }); });
    connect(high_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.shape.high = v; }); });
    connect(fall_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.shape.fall = v; }); });
    connect(exponentFalling_, &QCheckBox::toggled, this,
            [edit](bool on) { edit([on](GeneratorSettings &s) { s.shape.exponent_rise = !on; }); });
    connect(burst_, &QCheckBox::toggled, this, [edit](bool on) { edit([on](GeneratorSettings &s) { s.burst = on; }); });
    connect(cycles_, &QSpinBox::valueChanged, this, [edit](int n) { edit([n](GeneratorSettings &s) { s.cycles = n; }); });
    connect(trigger_, &QPushButton::clicked, generator_, &GeneratorController::triggerBurst);
    connect(modulation_, &QComboBox::currentIndexChanged, this, [edit](int i) {
        edit([i](GeneratorSettings &s) { s.modulation = Modulation(i); });
    });
    connect(depth_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.am_depth = v; }); });
    connect(deviation_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.fm_deviation = v; }); });
    connect(modFrequency_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.mod_frequency = v; }); });
    connect(modSource_, &QComboBox::currentIndexChanged, this, [this, edit](int i) {
        int source = modSource_->itemData(i).toInt();
        edit([source](GeneratorSettings &s) { s.mod_source = source; });
    });
    connect(sweep_, &QCheckBox::toggled, this, [edit](bool on) { edit([on](GeneratorSettings &s) { s.sweep = on; }); });
    connect(sweepLog_, &QCheckBox::toggled, this,
            [edit](bool on) { edit([on](GeneratorSettings &s) { s.sweep_log = on; }); });
    connect(sweepStart_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.sweep_start = v; }); });
    connect(sweepStop_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.sweep_stop = v; }); });
    connect(sweepSteps_, &QSpinBox::valueChanged, this,
            [edit](int n) { edit([n](GeneratorSettings &s) { s.sweep_steps = n; }); });
    connect(sweepStepMs_, &QDoubleSpinBox::valueChanged, this,
            [edit](double v) { edit([v](GeneratorSettings &s) { s.sweep_step_ms = v; }); });
    connect(file, &QPushButton::clicked, this, &GeneratorDock::loadWaveformFile);
    connect(fromFrame, &QPushButton::clicked, this,
            [this] { emit arbitraryFromFrame(arbitraryChannel_->currentIndex()); });
    connect(fromReference, &QPushButton::clicked, this, &GeneratorDock::arbitraryFromReference);
    connect(generator_, &GeneratorController::changed, this, &GeneratorDock::updateFromController);
    updateFromController();
}

void GeneratorDock::updateFromController()
{
    const GeneratorSettings &s = generator_->settings();
    const bool shapeMode = s.mode == GeneratorMode::Shape;
    const bool modulated = shapeMode && s.modulation != Modulation::None;
    QWidget *widgets[] = {output_, mode_, frequency_, shape_, amplitude_, offset_, phase_, duty_, rise_, high_, fall_,
                          exponentFalling_, burst_, cycles_, modulation_, depth_, deviation_, modFrequency_,
                          modSource_, sweep_, sweepLog_, sweepStart_, sweepStop_, sweepSteps_, sweepStepMs_};
    std::vector<std::unique_ptr<QSignalBlocker>> blockers;
    for (auto *w : widgets)
        blockers.push_back(std::make_unique<QSignalBlocker>(w));

    output_->setEnabled(generator_->available());
    output_->setChecked(s.output);
    QString status = !generator_->available() ? tr("No generator connected") : generator_->error();
    if (!status.isEmpty())
        status[0] = status[0].toUpper();
    status_->setText(status);
    form_->setRowVisible(status_, !status_->text().isEmpty());
    mode_->setCurrentIndex(int(s.mode));
    frequency_->setValue(s.frequency);
    frequency_->setEnabled(!(shapeMode && s.sweep));
    shape_->setCurrentIndex(shape_->findData(int(s.shape.kind)));
    amplitude_->setValue(s.amplitude);
    offset_->setValue(s.offset);
    phase_->setValue(s.shape.phase);
    duty_->setValue(s.shape.duty);
    rise_->setValue(s.shape.rise);
    high_->setValue(s.shape.high);
    fall_->setValue(s.shape.fall);
    exponentFalling_->setChecked(!s.shape.exponent_rise);
    burst_->setChecked(s.burst);
    cycles_->setValue(s.cycles);
    trigger_->setEnabled(s.output && s.burst && generator_->available());
    modulation_->setCurrentIndex(int(s.modulation));
    depth_->setValue(s.am_depth);
    deviation_->setValue(s.fm_deviation);
    modFrequency_->setValue(s.mod_frequency);
    modFrequency_->setEnabled(s.mod_source == processing::INTERNAL_MODULATION || s.modulation == Modulation::FM);
    modSource_->setCurrentIndex(modSource_->findData(s.mod_source));
    sweep_->setChecked(s.sweep);
    sweepLog_->setChecked(s.sweep_log);
    sweepStart_->setValue(s.sweep_start);
    sweepStop_->setValue(s.sweep_stop);
    sweepSteps_->setValue(s.sweep_steps);
    sweepStepMs_->setValue(s.sweep_step_ms);
    const auto &arb = generator_->arbitrary();
    arbitrary_->setText(arb.values.empty() ? tr("none loaded") : QString::fromStdString(arb.description));
    arbitrary_->setToolTip(arb.values.empty() ? QString() : tr("%n samples per period", "", int(arb.values.size())));

    const auto kind = s.shape.kind;
    const bool noise = kind == dds::ShapeKind::Noise || kind == dds::ShapeKind::Gauss;
    form_->setRowVisible(shape_, shapeMode);
    form_->setRowVisible(amplitude_, shapeMode);
    form_->setRowVisible(offset_, shapeMode);
    form_->setRowVisible(phase_, shapeMode && !noise);
    form_->setRowVisible(duty_, shapeMode && (kind == dds::ShapeKind::Square || kind == dds::ShapeKind::Ramp));
    form_->setRowVisible(trapezoid_, shapeMode && kind == dds::ShapeKind::Trapezoid);
    form_->setRowVisible(exponentFalling_, shapeMode && kind == dds::ShapeKind::Exponent);
    form_->setRowVisible(burstRow_, shapeMode);
    form_->setRowVisible(modulation_, shapeMode);
    form_->setRowVisible(depth_, modulated && s.modulation == Modulation::AM);
    form_->setRowVisible(deviation_, modulated && s.modulation == Modulation::FM);
    form_->setRowVisible(modFrequency_, modulated);
    form_->setRowVisible(modSource_, modulated);
    QString warning;
    if (modulated && s.modulation == Modulation::FM)
        warning = tr("FM does not work on the tested 6254BD, with the vendor software either: the output is an "
                     "unmodulated sine at half the frequency.");
    else if (modulated && s.mod_source != processing::INTERNAL_MODULATION)
        warning = tr("Modulation from a scope input does not work on the tested 6254BD, with the vendor software "
                     "either: the amplitude stays at about 1 - depth/2.");
    modulationWarning_->setText(warning);
    form_->setRowVisible(modulationWarning_, !warning.isEmpty());
    form_->setRowVisible(sweepRow_, shapeMode);
    for (QWidget *w : {static_cast<QWidget *>(sweepStart_), static_cast<QWidget *>(sweepStop_),
                       static_cast<QWidget *>(sweepSteps_), static_cast<QWidget *>(sweepStepMs_)})
        form_->setRowVisible(w, shapeMode && s.sweep);
    form_->setRowVisible(arbitrary_, !shapeMode);
    form_->setRowVisible(arbitrarySources_, !shapeMode);

    if (generator_->sweepFrequency())
        sweepDisplay_->start();
    else
        sweepDisplay_->stop();
    showSweepFrequency();
}

void GeneratorDock::showSweepFrequency()
{
    auto f = generator_->sweepFrequency();
    sweepAt_->setText(f ? tr("at %1 Hz").arg(*f, 0, 'g', 6) : QString());
}

void GeneratorDock::loadWaveformFile()
{
    QString path = QFileDialog::getOpenFileName(this, tr("Arbitrary waveform"), QString(),
                                                tr("Text files (*.txt *.csv);;All files (*)"));
    if (path.isEmpty())
        return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QMessageBox::warning(this, tr("Arbitrary waveform"), tr("Cannot read %1: %2").arg(path, file.errorString()));
        return;
    }
    std::string error;
    auto values = processing::parseWaveform(file.readAll().toStdString(), error);
    if (values.empty()) {
        QMessageBox::warning(this, tr("Arbitrary waveform"), tr("%1: %2").arg(path, QString::fromStdString(error)));
        return;
    }
    generator_->setArbitrary({std::move(values), QFileInfo(path).fileName().toStdString()},
                             generator_->settings().frequency);
}
