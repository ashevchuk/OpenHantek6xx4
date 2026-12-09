// SPDX-License-Identifier: GPL-3.0-or-later

#include "docks.h"

#include "decodedocks.h"
#include "format.h"
#include "generatordock.h"
#include "recorderdock.h"
#include "settingsmodel.h"
#include "widgets/colorbox.h"

#include <h6xx4/description.h>
#include <h6xx4/names.h>

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QRadioButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QHeaderView>
#include <QStandardItemModel>
#include <QTableWidget>

#include <algorithm>
#include <cmath>
#include <functional>

using processing::ScopeSettings;

namespace {

const auto &DEVICE = h6xx4::HANTEK_6254BD;
constexpr double DEFAULT_FIXED_RATE = 1e6; // offered when a fixed rate is first enabled
constexpr int READOUT_SPACING = 12; // pixels between cursor readout columns
constexpr int CELL_PADDING = 12;    // pixels around the text of a table cell
constexpr int SPECTRUM_DARKER = 150; // spectra in a darker shade of the channel colour, as on the screen

double vdivVolts(int index)
{
    const auto &v = h6xx4::vdivs[index];
    return double(v[0]) / double(v[1]);
}

QWidget *dockBody(QDockWidget *dock, QLayout *layout)
{
    auto *body = new QWidget(dock);
    body->setLayout(layout);
    dock->setWidget(body);
    return body;
}

void setItemEnabled(QComboBox *box, int index, bool enabled)
{
    auto *model = qobject_cast<QStandardItemModel *>(box->model());
    if (auto *item = model ? model->item(index) : nullptr)
        item->setEnabled(enabled);
}

} // namespace

ResultDocks addDocks(QMainWindow *window, SettingsModel *model, GeneratorController *generator)
{
    window->addDockWidget(Qt::RightDockWidgetArea, new ChannelDock(model, window));
    window->addDockWidget(Qt::RightDockWidgetArea, new HorizontalDock(model, window));
    auto *trigger = new TriggerDock(model, window);
    auto *spectrum = new SpectrumDock(model, window);
    auto *math = new MathDock(model, window);
    auto *decodeSettings = new DecodeDock(model, window);
    auto *generatorDock = new GeneratorDock(generator, window);
    window->addDockWidget(Qt::RightDockWidgetArea, trigger);
    window->addDockWidget(Qt::RightDockWidgetArea, spectrum);
    window->addDockWidget(Qt::RightDockWidgetArea, math);
    window->addDockWidget(Qt::RightDockWidgetArea, decodeSettings);
    window->addDockWidget(Qt::RightDockWidgetArea, generatorDock);
    // The spectrum and math settings share tabs with the trigger to keep
    // the column short enough for small screens.
    window->tabifyDockWidget(trigger, spectrum);
    window->tabifyDockWidget(spectrum, math);
    window->tabifyDockWidget(math, decodeSettings);
    window->tabifyDockWidget(decodeSettings, generatorDock);
    trigger->raise();
    // The right column keeps its full height; measurements go below the screen.
    window->setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
    auto *measurements = new MeasurementsDock(model, window);
    auto *cursors = new CursorDock(model, window);
    window->addDockWidget(Qt::BottomDockWidgetArea, measurements);
    window->addDockWidget(Qt::BottomDockWidgetArea, cursors);
    auto *recorder = new RecorderDock(window);
    window->addDockWidget(Qt::BottomDockWidgetArea, recorder);
    auto *decoded = new DecodedDock(window);
    window->addDockWidget(Qt::BottomDockWidgetArea, decoded);
    window->tabifyDockWidget(measurements, cursors);
    window->tabifyDockWidget(cursors, recorder);
    window->tabifyDockWidget(recorder, decoded);
    measurements->raise();
    return {measurements, cursors, recorder, decoded, generatorDock};
}

ChannelDock::ChannelDock(SettingsModel *model, QWidget *parent)
    : QDockWidget(tr("Channels"), parent), model_(model)
{
    setObjectName("channelDock");
    auto *layout = new QGridLayout;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        Row &r = rows_[ch];
        r.enabled = new QCheckBox(tr("CH&%1").arg(ch + 1));
        r.color = new ColorBox(model_->color(ch));
        r.color->setToolTip(tr("Trace colour of CH%1").arg(ch + 1));
        r.vdiv = new QComboBox;
        r.vdiv->setToolTip(tr("Volts per division at the probe tip"));
        for (int i = 0; i < h6xx4::NUM_VDIVS; i++)
            r.vdiv->addItem(QString());
        r.coupling = new QComboBox;
        for (auto name : h6xx4::COUPLING_NAMES)
            r.coupling->addItem(QString::fromUtf8(name.data(), int(name.size())));
        r.probe = new QComboBox;
        r.probe->setToolTip(tr("Probe attenuation"));
        for (uint16_t f : DEVICE.probe_factors)
            r.probe->addItem(QStringLiteral("x%1").arg(f), f);
        r.bandwidthLimit = new QCheckBox(tr("BW limit"));
        r.bandwidthLimit->setToolTip(tr("Front-end bandwidth limit"));
        r.invert = new QCheckBox(tr("Inv"));
        r.invert->setToolTip(tr("Show and measure the channel inverted; the trigger sees the signal as it is"));

        int col = 0;
        layout->addWidget(r.enabled, ch, col++);
        layout->addWidget(r.color, ch, col++);
        layout->addWidget(r.vdiv, ch, col++);
        layout->addWidget(r.coupling, ch, col++);
        layout->addWidget(r.probe, ch, col++);
        layout->addWidget(r.bandwidthLimit, ch, col++);
        layout->addWidget(r.invert, ch, col++);

        connect(r.enabled, &QCheckBox::toggled, this,
                [this, ch](bool on) { model_->edit([&](ScopeSettings &s) { s.channels[ch].enabled = on; }); });
        connect(r.color, &ColorBox::colorChanged, this, [this, ch](QColor c) { model_->setColor(ch, c); });
        connect(r.vdiv, &QComboBox::currentIndexChanged, this, [this, ch](int i) {
            if (i >= 0)
                model_->edit([&](ScopeSettings &s) { s.channels[ch].vdiv = i; });
        });
        connect(r.coupling, &QComboBox::currentIndexChanged, this, [this, ch](int i) {
            if (i >= 0)
                model_->edit([&](ScopeSettings &s) { s.channels[ch].coupling = h6xx4::Coupling(i); });
        });
        connect(r.probe, &QComboBox::currentIndexChanged, this, [this, ch](int i) {
            if (i >= 0)
                model_->edit([&](ScopeSettings &s) { s.channels[ch].probe = rows_[ch].probe->itemData(i).toDouble(); });
        });
        connect(r.bandwidthLimit, &QCheckBox::toggled, this, [this, ch](bool on) {
            model_->edit([&](ScopeSettings &s) { s.channels[ch].bandwidth_limit = on; });
        });
        connect(r.invert, &QCheckBox::toggled, this,
                [this, ch](bool on) { model_->edit([&](ScopeSettings &s) { s.channels[ch].invert = on; }); });
    }
    layout->setColumnStretch(2, 1);
    dockBody(this, layout);
    connect(model_, &SettingsModel::changed, this, &ChannelDock::updateFromModel);
    connect(model_, &SettingsModel::colorsChanged, this, &ChannelDock::updateColors);
    updateFromModel();
}

void ChannelDock::updateColors()
{
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        QSignalBlocker block(rows_[ch].color);
        rows_[ch].color->setColor(model_->color(ch));
    }
}

void ChannelDock::updateFromModel()
{
    const auto &s = model_->scope();
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        const auto &c = s.channels[ch];
        Row &r = rows_[ch];
        QSignalBlocker b1(r.enabled), b2(r.vdiv), b3(r.coupling), b4(r.probe), b5(r.bandwidthLimit), b6(r.invert);
        r.enabled->setChecked(c.enabled);
        for (int i = 0; i < h6xx4::NUM_VDIVS; i++)
            r.vdiv->setItemText(i, siFormat(vdivVolts(i) * c.probe, "V") + tr("/div"));
        r.vdiv->setCurrentIndex(c.vdiv);
        r.coupling->setCurrentIndex(c.coupling);
        r.probe->setCurrentIndex(r.probe->findData(c.probe));
        r.bandwidthLimit->setChecked(c.bandwidth_limit);
        r.invert->setChecked(c.invert);
        for (QWidget *w : {static_cast<QWidget *>(r.vdiv), static_cast<QWidget *>(r.coupling),
                           static_cast<QWidget *>(r.probe), static_cast<QWidget *>(r.bandwidthLimit),
                           static_cast<QWidget *>(r.invert)})
            w->setEnabled(c.enabled);
    }
}

HorizontalDock::HorizontalDock(SettingsModel *model, QWidget *parent)
    : QDockWidget(tr("Horizontal"), parent), model_(model)
{
    setObjectName("horizontalDock");
    timebase_ = new QComboBox;
    for (int i = 0; i < h6xx4::NUM_TIMEBASES; i++) {
        const auto &tb = h6xx4::timebases[i];
        QString text = siFormat(double(tb[0]) / double(tb[1]), "s") + tr("/div");
        if (i >= h6xx4::FIRST_ROLL_TIMEBASE)
            text += tr(" (roll)");
        timebase_->addItem(text);
    }
    fixedRate_ = new QCheckBox(tr("Fixed sample rate"));
    fixedRate_->setToolTip(tr("Sample at a chosen rate instead of the timebase's; the record fills the screen"));
    sampleRate_ = new QDoubleSpinBox;
    sampleRate_->setRange(1, h6xx4::SAMPLE_CLOCK);
    sampleRate_->setDecimals(0);
    sampleRate_->setSuffix(tr(" Sa/s"));
    sampleRate_->setStepType(QAbstractSpinBox::AdaptiveDecimalStepType);
    sampleRate_->setKeyboardTracking(false);
    sampleRate_->setValue(DEFAULT_FIXED_RATE);
    effectiveRate_ = new QLabel;
    recordLength_ = new QComboBox;
    for (uint32_t n : DEVICE.record_lengths)
        recordLength_->addItem(QString::number(n), n);
    peakDetect_ = new QCheckBox(tr("Peak detect"));
    peakDetect_->setToolTip(tr("Keep the extremes between samples; samples alternate maximum and minimum"));

    auto *layout = new QFormLayout;
    layout->addRow(tr("Timebase"), timebase_);
    layout->addRow(fixedRate_, sampleRate_);
    format_ = new QComboBox;
    format_->addItems({tr("Y-T"), tr("X-Y lines"), tr("X-Y dots")});
    format_->setToolTip(tr("X-Y: two channels, each with its V/div and position, drive x and y; the samples on "
                           "screen in Y-T are drawn"));
    xyLabel_ = new QLabel(tr("X, Y"));
    xyX_ = new QComboBox;
    xyY_ = new QComboBox;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        xyX_->addItem(tr("CH%1").arg(ch + 1));
        xyY_->addItem(tr("CH%1").arg(ch + 1));
    }
    xyX_->setToolTip(tr("Channel on the x axis"));
    xyY_->setToolTip(tr("Channel on the y axis"));
    auto *rateRow = new QHBoxLayout;
    rateRow->addWidget(effectiveRate_);
    rateRow->addStretch();
    rateRow->addWidget(new QLabel(tr("Format")));
    rateRow->addWidget(format_);
    layout->addRow(tr("Sample rate"), rateRow);
    interpolation_ = new QComboBox;
    interpolation_->addItems({tr("Step"), tr("Linear"), tr("Sin(x)/x")});
    interpolation_->setToolTip(tr("How the trace joins the samples; sin(x)/x reconstructs the signal between "
                                  "sparse samples (fewer than 100 per division)"));
    auto *recordRow = new QHBoxLayout;
    recordRow->addWidget(recordLength_);
    recordRow->addStretch();
    // X-Y joins no samples: its channel choice takes the place of the lines.
    interpolationLabel_ = new QLabel(tr("Lines"));
    recordRow->addWidget(interpolationLabel_);
    recordRow->addWidget(interpolation_);
    recordRow->addWidget(xyLabel_);
    recordRow->addWidget(xyX_);
    recordRow->addWidget(xyY_);
    layout->addRow(tr("Record length"), recordRow);
    average_ = new QComboBox;
    average_->addItem(tr("Off"), 1);
    for (int n : {2, 4, 8, 16, 32, 64, 128})
        average_->addItem(tr("%1 frames").arg(n), n);
    average_->setToolTip(tr("Average consecutive frames against noise (not in roll mode)"));
    auto *acquisitionRow = new QHBoxLayout;
    acquisitionRow->addWidget(peakDetect_);
    acquisitionRow->addStretch();
    acquisitionRow->addWidget(new QLabel(tr("Average")));
    acquisitionRow->addWidget(average_);
    layout->addRow(acquisitionRow);
    dockBody(this, layout);

    connect(timebase_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.timebase = i; });
    });
    connect(fixedRate_, &QCheckBox::toggled, this, [this](bool on) {
        double rate = sampleRate_->value();
        model_->edit([&](ScopeSettings &s) { s.sample_rate = on ? rate : 0; });
    });
    connect(sampleRate_, &QDoubleSpinBox::valueChanged, this, [this](double rate) {
        if (fixedRate_->isChecked())
            model_->edit([&](ScopeSettings &s) { s.sample_rate = rate; });
    });
    connect(recordLength_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.record_length = recordLength_->itemData(i).toUInt(); });
    });
    connect(peakDetect_, &QCheckBox::toggled, this,
            [this](bool on) { model_->edit([&](ScopeSettings &s) { s.peak_detect = on; }); });
    connect(format_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.format = processing::DisplayFormat(i); });
    });
    connect(xyX_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.xy_x = i; });
    });
    connect(xyY_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.xy_y = i; });
    });
    connect(interpolation_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.interpolation = processing::Interpolation(i); });
    });
    connect(average_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.average = average_->itemData(i).toInt(); });
    });
    connect(model_, &SettingsModel::changed, this, &HorizontalDock::updateFromModel);
    updateFromModel();
}

void HorizontalDock::updateFromModel()
{
    const auto &s = model_->scope();
    QSignalBlocker b1(timebase_), b2(fixedRate_), b3(sampleRate_), b4(recordLength_), b5(peakDetect_), b6(average_), b7(interpolation_),
        b8(format_), b9(xyX_), b10(xyY_);
    bool fixed = s.sample_rate > 0;
    timebase_->setCurrentIndex(s.timebase);
    timebase_->setEnabled(!fixed);
    fixedRate_->setChecked(fixed);
    sampleRate_->setEnabled(fixed);
    if (fixed)
        sampleRate_->setValue(s.sample_rate);
    auto d = s.to_device();
    effectiveRate_->setText(d.mask ? siFormat(h6xx4::capture_rate(d), "Sa/s") + (d.roll ? tr(", roll") : QString())
                                   : tr("no channel enabled"));
    uint32_t limit = h6xx4::max_depth(d.mask);
    for (int i = 0; i < recordLength_->count(); i++)
        setItemEnabled(recordLength_, i, !limit || recordLength_->itemData(i).toUInt() <= limit);
    recordLength_->setCurrentIndex(recordLength_->findData(d.depth));
    recordLength_->setEnabled(!d.roll);
    peakDetect_->setChecked(s.peak_detect);
    interpolation_->setCurrentIndex(int(s.interpolation));
    format_->setCurrentIndex(int(s.format));
    xyX_->setCurrentIndex(s.xy_x);
    xyY_->setCurrentIndex(s.xy_y);
    const bool xy = s.format != processing::DisplayFormat::YT;
    for (QWidget *w : {static_cast<QWidget *>(xyLabel_), static_cast<QWidget *>(xyX_), static_cast<QWidget *>(xyY_)})
        w->setVisible(xy);
    interpolationLabel_->setVisible(!xy);
    interpolation_->setVisible(!xy);
    int averageIndex = average_->findData(s.average);
    average_->setCurrentIndex(averageIndex < 0 ? 0 : averageIndex);
    average_->setEnabled(!s.roll());
}

TriggerDock::TriggerDock(SettingsModel *model, QWidget *parent)
    : QDockWidget(tr("Trigger"), parent), model_(model)
{
    setObjectName("triggerDock");
    sweep_ = new QComboBox;
    sweep_->addItems({tr("Auto"), tr("Normal"), tr("Single")});
    source_ = new QComboBox;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        source_->addItem(tr("CH%1").arg(ch + 1));
    type_ = new QComboBox;
    type_->addItems({tr("Edge"), tr("Pulse width")});
    type_->setToolTip(tr("Pulse width: triggers at the end of a pulse whose width meets the condition"));
    slope_ = new QComboBox;
    slope_->addItems({tr("Rising"), tr("Falling")});
    polarity_ = new QComboBox;
    polarity_->addItems({tr("Positive"), tr("Negative")});
    polarity_->setToolTip(tr("A positive pulse is high between a rising and a falling edge"));
    condition_ = new QComboBox;
    condition_->addItems({tr("= width (±5 %)"), tr("≠ width"), tr("> width"), tr("< width")});
    width_ = new QDoubleSpinBox;
    width_->setDecimals(3);
    width_->setRange(0.001, 999.999);
    width_->setKeyboardTracking(false);
    width_->setToolTip(tr("Pulse width, in steps of 8 ns"));
    widthUnit_ = new QComboBox;
    for (auto [name, seconds] : {std::pair{"ns", 1e-9}, {"µs", 1e-6}, {"ms", 1e-3}, {"s", 1.0}})
        widthUnit_->addItem(QString::fromUtf8(name), seconds);
    widthRow_ = new QHBoxLayout;
    widthRow_->addWidget(width_, 1);
    widthRow_->addWidget(widthUnit_);
    level_ = new QDoubleSpinBox;
    level_->setSuffix(tr(" V"));
    level_->setDecimals(3);
    level_->setKeyboardTracking(false);
    level_->setToolTip(tr("Trigger level at the probe tip"));
    position_ = new QSpinBox;
    position_->setRange(0, 100);
    position_->setSuffix(tr(" %"));
    position_->setToolTip(tr("Part of the record before the trigger"));

    auto *layout = layout_ = new QFormLayout;
    layout->addRow(tr("Mode"), sweep_);
    layout->addRow(tr("Source"), source_);
    layout->addRow(tr("Type"), type_);
    layout->addRow(tr("Slope"), slope_);
    pulseRow_ = new QHBoxLayout;
    pulseRow_->addWidget(polarity_);
    pulseRow_->addWidget(condition_, 1);
    layout->addRow(tr("Pulse"), pulseRow_);
    layout->addRow(tr("Width"), widthRow_);
    layout->addRow(tr("Level"), level_);
    layout->addRow(tr("Position"), position_);
    dockBody(this, layout);

    connect(sweep_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.sweep = processing::Sweep(i); });
    });
    connect(source_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.trigger_source = i; });
    });
    connect(slope_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.trigger_falling = i == 1; });
    });
    connect(type_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.trigger_type = processing::TriggerType(i); });
    });
    connect(polarity_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.pulse_positive = i == 0; });
    });
    connect(condition_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.pulse_condition = uint8_t(i); });
    });
    auto applyWidth = [this] {
        double seconds = width_->value() * widthUnit_->currentData().toDouble();
        model_->edit([&](ScopeSettings &s) { s.pulse_width = seconds; });
    };
    connect(width_, &QDoubleSpinBox::valueChanged, this, applyWidth);
    connect(widthUnit_, &QComboBox::currentIndexChanged, this, applyWidth);
    connect(level_, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { model_->edit([&](ScopeSettings &s) { s.trigger_volts = v; }); });
    connect(position_, &QSpinBox::valueChanged, this,
            [this](int v) { model_->edit([&](ScopeSettings &s) { s.trigger_position = v; }); });
    connect(model_, &SettingsModel::changed, this, &TriggerDock::updateFromModel);
    updateFromModel();
}

void TriggerDock::updateFromModel()
{
    const auto &s = model_->scope();
    QSignalBlocker b1(sweep_), b2(source_), b3(slope_), b4(level_), b5(position_);
    QSignalBlocker b6(type_), b7(polarity_), b8(condition_), b9(width_), b10(widthUnit_);
    sweep_->setCurrentIndex(int(s.sweep));
    source_->setCurrentIndex(s.trigger_source);
    slope_->setCurrentIndex(s.trigger_falling ? 1 : 0);
    const bool pulse = s.trigger_type == processing::TriggerType::PulseWidth;
    type_->setCurrentIndex(int(s.trigger_type));
    layout_->setRowVisible(slope_, !pulse);
    layout_->setRowVisible(pulseRow_, pulse);
    layout_->setRowVisible(widthRow_, pulse);
    polarity_->setCurrentIndex(s.pulse_positive ? 0 : 1);
    condition_->setCurrentIndex(s.pulse_condition);
    // The largest unit that keeps the number at 1 or more.
    int unit = widthUnit_->count() - 1;
    while (unit > 0 && s.pulse_width < widthUnit_->itemData(unit).toDouble())
        unit--;
    widthUnit_->setCurrentIndex(unit);
    width_->setValue(s.pulse_width / widthUnit_->itemData(unit).toDouble());
    // The level spans the trigger source's screen, in steps of one screen code.
    double perCode = s.volts_per_div(s.trigger_source) / h6xx4::CODES_PER_DIV;
    int zero = s.channels[s.trigger_source].zero_code;
    level_->setRange(-zero * perCode, (255 - zero) * perCode);
    level_->setSingleStep(perCode);
    level_->setDecimals(std::max(3, int(std::ceil(-std::log10(perCode))) + 1));
    level_->setValue(s.trigger_volts);
    position_->setValue(s.trigger_position);
}

SpectrumDock::SpectrumDock(SettingsModel *model, QWidget *parent)
    : QDockWidget(tr("Spectrum"), parent), model_(model)
{
    setObjectName("spectrumDock");
    auto *layout = new QFormLayout;
    auto *channels = new QHBoxLayout;
    for (int ch = 0; ch < processing::TRACE_COUNT; ch++) {
        shown_[ch] = new QCheckBox(ch == processing::MATH_TRACE ? tr("M") : tr("CH%1").arg(ch + 1));
        channels->addWidget(shown_[ch]);
        connect(shown_[ch], &QCheckBox::toggled, this,
                [this, ch](bool on) { model_->edit([&](ScopeSettings &s) { s.spectrum[ch] = on; }); });
    }
    layout->addRow(tr("Show"), channels);
    window_ = new QComboBox;
    for (int i = 0; i < processing::WINDOW_FUNCTION_COUNT; i++)
        window_->addItem(QString::fromUtf8(processing::windowFunctionName(processing::WindowFunction(i))));
    window_->setToolTip(tr("Window function of the DFT"));
    layout->addRow(tr("Window"), window_);
    dbPerDiv_ = new QComboBox;
    for (int db : {1, 2, 5, 10, 20, 50})
        dbPerDiv_->addItem(tr("%1 dB/div").arg(db), db);
    dbPerDiv_->setToolTip(tr("0 dBV (1 V rms) starts at the top of the screen; drag SP1..SP4 and SPM on the left "
                             "of the screen to move a spectrum up or down"));
    layout->addRow(tr("Scale"), dbPerDiv_);
    hzPerDiv_ = new QComboBox;
    hzPerDiv_->setToolTip(tr("Frequency per division, from 0 Hz at the left edge"));
    layout->addRow(tr("Frequency"), hzPerDiv_);
    dockBody(this, layout);

    connect(window_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.window_function = processing::WindowFunction(i); });
    });
    connect(dbPerDiv_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.spectrum_db_per_div = dbPerDiv_->itemData(i).toDouble(); });
    });
    connect(hzPerDiv_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.spectrum_hz_per_div = hzPerDiv_->itemData(i).toDouble(); });
    });
    connect(model_, &SettingsModel::changed, this, &SpectrumDock::updateFromModel);
    updateFromModel();
}

void SpectrumDock::updateFromModel()
{
    const auto &s = model_->scope();
    QSignalBlocker b1(window_), b2(dbPerDiv_), b3(hzPerDiv_);
    for (int ch = 0; ch < processing::TRACE_COUNT; ch++) {
        QSignalBlocker b(shown_[ch]);
        shown_[ch]->setChecked(s.spectrum[ch]);
        shown_[ch]->setEnabled(ch == processing::MATH_TRACE ? s.math.enabled : s.channels[ch].enabled);
    }
    window_->setCurrentIndex(int(s.window_function));
    dbPerDiv_->setCurrentIndex(dbPerDiv_->findData(s.spectrum_db_per_div));
    // 1-2-5 steps up to the full range, which is the first entry.
    auto d = s.to_device();
    double full = d.mask ? h6xx4::capture_rate(d) / 2 / processing::DIVS_TIME : 0;
    hzPerDiv_->clear();
    hzPerDiv_->addItem(full > 0 ? tr("Full (%1/div)").arg(siFormat(full, "Hz")) : tr("Full"), 0.0);
    for (double decade = 1e-3; decade < full; decade *= 10)
        for (double m : {1.0, 2.0, 5.0})
            if (decade * m < full)
                hzPerDiv_->addItem(siFormat(decade * m, "Hz") + tr("/div"), decade * m);
    int index = hzPerDiv_->findData(s.spectrum_hz_per_div);
    hzPerDiv_->setCurrentIndex(index < 0 ? 0 : index);
}

namespace {

enum Column {
    Channel, Vpp, Min, Max, Top, Base, Middle, Amplitude, Dc, CycleMean, Ac, Rms, Dbv, PlusOvershoot, MinusOvershoot,
    Frequency, Period, Rise, Fall, Duty, MinusDuty, PlusWidth, MinusWidth, Thd, Columns
};

struct ColumnInfo {
    const char *key; // stored in the settings
    const char *title;
    bool shown;      // by default
};

// Titles are translated where they are used.
const ColumnInfo COLUMNS[Columns] = {
    {"channel", QT_TRANSLATE_NOOP("MeasurementsDock", "Channel"), true},
    {"vpp", QT_TRANSLATE_NOOP("MeasurementsDock", "Vpp"), true},
    {"min", QT_TRANSLATE_NOOP("MeasurementsDock", "Min"), true},
    {"max", QT_TRANSLATE_NOOP("MeasurementsDock", "Max"), true},
    {"top", QT_TRANSLATE_NOOP("MeasurementsDock", "Top"), false},
    {"base", QT_TRANSLATE_NOOP("MeasurementsDock", "Base"), false},
    {"middle", QT_TRANSLATE_NOOP("MeasurementsDock", "Middle"), false},
    {"amplitude", QT_TRANSLATE_NOOP("MeasurementsDock", "Amplitude"), true},
    {"dc", QT_TRANSLATE_NOOP("MeasurementsDock", "DC"), true},
    {"cycleMean", QT_TRANSLATE_NOOP("MeasurementsDock", "Cycle mean"), false},
    {"acRms", QT_TRANSLATE_NOOP("MeasurementsDock", "AC rms"), true},
    {"rms", QT_TRANSLATE_NOOP("MeasurementsDock", "RMS"), true},
    {"dbv", QT_TRANSLATE_NOOP("MeasurementsDock", "dBV"), true},
    {"overshoot", QT_TRANSLATE_NOOP("MeasurementsDock", "+Overshoot"), false},
    {"undershoot", QT_TRANSLATE_NOOP("MeasurementsDock", "−Overshoot"), false},
    {"frequency", QT_TRANSLATE_NOOP("MeasurementsDock", "Frequency"), true},
    {"period", QT_TRANSLATE_NOOP("MeasurementsDock", "Period"), true},
    {"rise", QT_TRANSLATE_NOOP("MeasurementsDock", "Rise"), true},
    {"fall", QT_TRANSLATE_NOOP("MeasurementsDock", "Fall"), true},
    {"duty", QT_TRANSLATE_NOOP("MeasurementsDock", "Duty"), true},
    {"negativeDuty", QT_TRANSLATE_NOOP("MeasurementsDock", "−Duty"), false},
    {"positiveWidth", QT_TRANSLATE_NOOP("MeasurementsDock", "+Width"), true},
    {"negativeWidth", QT_TRANSLATE_NOOP("MeasurementsDock", "−Width"), true},
    {"thd", QT_TRANSLATE_NOOP("MeasurementsDock", "THD"), true},
};

QString orDash(double v, const std::function<QString(double)> &format)
{
    return std::isnan(v) || std::isinf(v) ? QStringLiteral("–") : format(v);
}

} // namespace

MathDock::MathDock(SettingsModel *model, QWidget *parent) : QDockWidget(tr("Math"), parent), model_(model)
{
    setObjectName("mathDock");
    auto *layout = new QFormLayout;
    auto *show = new QHBoxLayout;
    enabled_ = new QCheckBox(tr("M"));
    enabled_->setToolTip(tr("Show the math channel M"));
    color_ = new ColorBox(model_->color(processing::MATH_TRACE));
    color_->setToolTip(tr("Trace colour of M"));
    show->addWidget(enabled_);
    show->addWidget(color_);
    show->addStretch(1);
    layout->addRow(tr("Show"), show);
    auto *function = new QHBoxLayout;
    sourceA_ = new QComboBox;
    sourceB_ = new QComboBox;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        sourceA_->addItem(tr("CH%1").arg(ch + 1));
        sourceB_->addItem(tr("CH%1").arg(ch + 1));
    }
    operation_ = new QComboBox;
    for (int i = 0; i < processing::MATH_OPERATION_COUNT; i++)
        operation_->addItem(QString::fromUtf8(processing::mathOperationSymbol(processing::MathOperation(i))));
    operation_->setToolTip(tr("Sample by sample, of the volts at the probe tips; a quotient by 0 V repeats the "
                              "previous one"));
    function->addWidget(sourceA_, 1);
    function->addWidget(operation_);
    function->addWidget(sourceB_, 1);
    layout->addRow(tr("M ="), function);
    scale_ = new QComboBox;
    scale_->setToolTip(tr("Scale of M; drag M on the left of the screen to move it up or down"));
    for (double scale : processing::mathScales())
        scale_->addItem(QString(), scale);
    layout->addRow(tr("Scale"), scale_);
    dockBody(this, layout);

    connect(enabled_, &QCheckBox::toggled, this,
            [this](bool on) { model_->edit([&](ScopeSettings &s) { s.math.enabled = on; }); });
    connect(color_, &ColorBox::colorChanged, this,
            [this](QColor c) { model_->setColor(processing::MATH_TRACE, c); });
    connect(sourceA_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.math.source_a = i; });
    });
    connect(sourceB_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.math.source_b = i; });
    });
    connect(operation_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.math.operation = processing::MathOperation(i); });
    });
    connect(scale_, &QComboBox::currentIndexChanged, this, [this](int i) {
        if (i >= 0)
            model_->edit([&](ScopeSettings &s) { s.math.scale = scale_->itemData(i).toDouble(); });
    });
    connect(model_, &SettingsModel::changed, this, &MathDock::updateFromModel);
    connect(model_, &SettingsModel::colorsChanged, this, [this] {
        QSignalBlocker block(color_);
        color_->setColor(model_->color(processing::MATH_TRACE));
    });
    updateFromModel();
}

void MathDock::updateFromModel()
{
    const auto &m = model_->scope().math;
    QSignalBlocker b1(enabled_), b2(sourceA_), b3(operation_), b4(sourceB_), b5(scale_);
    enabled_->setChecked(m.enabled);
    sourceA_->setCurrentIndex(m.source_a);
    operation_->setCurrentIndex(int(m.operation));
    sourceB_->setCurrentIndex(m.source_b);
    const QString unit = QString::fromUtf8(processing::mathUnit(m.operation));
    for (int i = 0; i < scale_->count(); i++)
        scale_->setItemText(i, siFormat(scale_->itemData(i).toDouble(), unit) + tr("/div"));
    // A stored scale between the steps shows the nearest step.
    int nearest = 0;
    for (int i = 1; i < scale_->count(); i++)
        if (std::fabs(std::log(scale_->itemData(i).toDouble() / m.scale))
            < std::fabs(std::log(scale_->itemData(nearest).toDouble() / m.scale)))
            nearest = i;
    scale_->setCurrentIndex(nearest);
}

MeasurementsDock::MeasurementsDock(SettingsModel *model, QWidget *parent)
    : QDockWidget(tr("Measurements"), parent), model_(model)
{
    setObjectName("measurementsDock");
    table_ = new QTableWidget(h6xx4::CHANNELS + 1, Columns, this); // the last row: math
    QStringList titles;
    for (const auto &c : COLUMNS)
        titles << tr(c.title);
    table_->setHorizontalHeaderLabels(titles);
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    // Fixed widths for the widest value, so the columns do not jump as values change.
    auto *header = table_->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::Fixed);
    const QFontMetrics metrics = table_->fontMetrics();
    for (int c = 0; c < Columns; c++) {
        QString widest = c == Channel     ? tr("CH4 (clipped)")
                         : c == Frequency ? QStringLiteral("88.888 kHz")
                                          : QStringLiteral("-888.8 mV");
        int text = std::max(metrics.horizontalAdvance(widest), header->fontMetrics().horizontalAdvance(
                                                                    table_->horizontalHeaderItem(c)->text()));
        header->resizeSection(c, text + CELL_PADDING);
    }
    for (int r = 0; r <= processing::MATH_TRACE; r++)
        for (int c = 0; c < Columns; c++) {
            auto *item = new QTableWidgetItem;
            item->setTextAlignment(c == Channel ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignRight | Qt::AlignVCenter);
            table_->setItem(r, c, item);
        }
    setWidget(table_);

    // The header's context menu shows and hides measurements.
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header, &QWidget::customContextMenuRequested, this, [this, header](const QPoint &pos) {
        QMenu menu;
        for (int c = Channel + 1; c < Columns; c++) {
            auto *action = menu.addAction(tr(COLUMNS[c].title));
            action->setCheckable(true);
            action->setChecked(!table_->isColumnHidden(c));
            connect(action, &QAction::toggled, this, [this, c](bool on) {
                table_->setColumnHidden(c, !on);
                QStringList shown;
                for (int k = Channel + 1; k < Columns; k++)
                    if (!table_->isColumnHidden(k))
                        shown << COLUMNS[k].key;
                model_->setShownMeasurements(shown);
            });
        }
        menu.exec(header->mapToGlobal(pos));
    });
    updateColumns();
}

void MeasurementsDock::updateColumns()
{
    const QStringList shown = model_->shownMeasurements();
    for (int c = Channel + 1; c < Columns; c++)
        table_->setColumnHidden(c, shown.isEmpty() ? !COLUMNS[c].shown : !shown.contains(COLUMNS[c].key));
}

void MeasurementsDock::showMeasurements(const std::array<processing::Measurements, h6xx4::CHANNELS> &all,
                                        const processing::Measurements &math, processing::MathOperation operation)
{
    auto seconds = [](double v) { return siFormat(v, "s", 4); };
    auto percent = [](double v) { return QStringLiteral("%1 %").arg(v * 100, 0, 'f', 1); };
    for (int row = 0; row <= processing::MATH_TRACE; row++) {
        const bool isMath = row == processing::MATH_TRACE;
        const auto &m = isMath ? math : all[row];
        table_->setRowHidden(row, !m.valid);
        if (!m.valid)
            continue;
        const QString unit = isMath ? QString::fromUtf8(processing::mathUnit(operation)) : QStringLiteral("V");
        auto volts = [&unit](double v) { return siFormat(v, unit, 4); };
        QString text[Columns];
        text[Channel] = (isMath ? tr("M") : tr("CH%1").arg(row + 1)) + (m.clipped ? tr(" (clipped)") : QString());
        text[Vpp] = volts(m.vpp);
        text[Min] = volts(m.vmin);
        text[Max] = volts(m.vmax);
        text[Top] = volts(m.top);
        text[Base] = volts(m.base);
        text[Middle] = volts(m.middle);
        text[Amplitude] = volts(m.amplitude);
        text[Dc] = volts(m.dc);
        text[CycleMean] = orDash(m.cycle_mean, volts);
        text[PlusOvershoot] = orDash(m.overshoot_positive, percent);
        text[MinusOvershoot] = orDash(m.overshoot_negative, percent);
        text[Rise] = orDash(m.rise, seconds);
        text[Fall] = orDash(m.fall, seconds);
        text[MinusDuty] = orDash(m.duty_negative, percent);
        text[Ac] = volts(m.ac);
        text[Rms] = volts(m.rms);
        // dBV only of volts.
        text[Dbv] = unit == QStringLiteral("V")
                        ? orDash(m.dbv, [](double v) { return QStringLiteral("%1").arg(v, 0, 'f', 1); })
                        : QStringLiteral("–");
        text[Frequency] = orDash(m.frequency, [](double v) { return siFormat(v, "Hz", 5); });
        text[Period] = orDash(m.period, seconds);
        text[Duty] = orDash(m.duty, percent);
        text[PlusWidth] = orDash(m.pulse_positive, seconds);
        text[MinusWidth] = orDash(m.pulse_negative, seconds);
        text[Thd] = orDash(m.thd, percent);
        for (int c = 0; c < Columns; c++)
            table_->item(row, c)->setText(text[c]);
        table_->item(row, Channel)->setForeground(model_->color(row));
    }
}

CursorDock::CursorDock(SettingsModel *model, QWidget *parent) : QDockWidget(tr("Cursors"), parent), model_(model)
{
    using namespace processing;
    setObjectName("cursorDock");
    auto *layout = new QGridLayout;
    const QString headers[] = {tr("Mouse"),  tr("Cursor"), tr("Δt, Δf"), tr("1/Δt"),  tr("ΔV, ΔdB"),
                               tr("t1, f1"), tr("t2, f2"), tr("V1, L1"), tr("V2, L2")};
    int col = 0;
    for (const auto &h : headers) {
        auto *label = new QLabel(h);
        label->setAlignment(col < 2 ? Qt::AlignLeft : Qt::AlignRight);
        layout->addWidget(label, 0, col++);
    }
    auto *group = new QButtonGroup(this);
    for (int index = 0; index < CURSOR_COUNT; index++) {
        Row &r = rows_[index];
        int ch = cursorChannel(index);
        const QString trace = ch == MATH_TRACE ? tr("M") : QString::number(ch + 1);
        QString name = index == MARKERS        ? tr("Markers")
                       : isSpectrumCursor(index) ? tr("SP%1").arg(trace)
                       : ch == MATH_TRACE        ? tr("M")
                                                 : tr("CH%1").arg(trace);
        r.selected = new QRadioButton(name);
        r.selected->setToolTip(tr("Move this cursor with the mouse on the screen"));
        group->addButton(r.selected, index);
        layout->addWidget(r.selected, index + 1, 0);
        r.shape = nullptr;
        if (index == MARKERS) {
            auto *label = new QLabel(tr("Time, zoom range"));
            label->setToolTip(tr("Markers 1 and 2: drag them on the screen or on the slider below it"));
            layout->addWidget(label, index + 1, 1);
        } else {
            r.shape = new QComboBox;
            if (isSpectrumCursor(index)) {
                r.shape->addItems({tr("Off"), tr("Frequency"), tr("Level"), tr("Frequency and level")});
                r.shape->setToolTip(tr("Markers: vertical lines for frequency, horizontal lines for level"));
            } else {
                r.shape->addItems({tr("Off"), tr("Time"), tr("Voltage"), tr("Time and voltage")});
                r.shape->setToolTip(tr("Markers: vertical lines for time, horizontal lines for voltage"));
            }
            layout->addWidget(r.shape, index + 1, 1);
            connect(r.shape, &QComboBox::currentIndexChanged, this, [this, index](int i) {
                if (i < 0)
                    return;
                auto c = model_->cursor(index);
                c.shape = CursorShape(i);
                model_->setCursor(index, c);
                if (c.shape != CursorShape::Off)
                    model_->selectCursor(index);
            });
        }
        for (int i = 0; i < Readouts; i++) {
            r.readouts[i] = new QLabel;
            r.readouts[i]->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            r.readouts[i]->setMinimumWidth(r.readouts[i]->fontMetrics().horizontalAdvance("-888.88 mV"));
            layout->addWidget(r.readouts[i], index + 1, 2 + i);
        }
        connect(r.selected, &QRadioButton::toggled, this, [this, index](bool on) {
            if (on)
                model_->selectCursor(index);
        });
    }
    layout->setHorizontalSpacing(READOUT_SPACING);
    layout->setRowStretch(CURSOR_COUNT + 1, 1);
    layout->setColumnStretch(Readouts + 2, 1);
    // Scrolled, so that many cursor rows do not take height from the screen.
    auto *body = new QWidget;
    body->setLayout(layout);
    auto *scroll = new QScrollArea(this);
    scroll->setWidget(body);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    setWidget(scroll);
    connect(model_, &SettingsModel::changed, this, &CursorDock::updateFromModel);
    connect(model_, &SettingsModel::cursorsChanged, this, &CursorDock::updateFromModel);
    connect(model_, &SettingsModel::colorsChanged, this, &CursorDock::updateColors);
    updateColors();
    updateFromModel();
}

void CursorDock::showScales(const processing::CursorScales &scales)
{
    scales_ = scales;
    updateFromModel();
}

bool CursorDock::cursorAvailable(int index) const
{
    if (index == processing::MARKERS)
        return true;
    int ch = processing::cursorChannel(index);
    const auto &s = model_->scope();
    bool enabled = ch == processing::MATH_TRACE ? s.math.enabled : s.channels[ch].enabled;
    return enabled && (!processing::isSpectrumCursor(index) || s.spectrum[ch]);
}

void CursorDock::updateColors()
{
    for (int index = 0; index < processing::CURSOR_COUNT; index++) {
        if (index == processing::MARKERS)
            continue;
        QColor color = model_->color(processing::cursorChannel(index));
        if (processing::isSpectrumCursor(index))
            color = color.darker(SPECTRUM_DARKER);
        QPalette p = rows_[index].selected->palette();
        p.setColor(QPalette::WindowText, color);
        p.setColor(QPalette::ButtonText, color);
        rows_[index].selected->setPalette(p);
    }
}

void CursorDock::updateFromModel()
{
    for (int index = 0; index < processing::CURSOR_COUNT; index++) {
        Row &r = rows_[index];
        // Rows of channels that are off and spectra that are not shown are hidden.
        bool available = cursorAvailable(index);
        QSignalBlocker b1(r.selected);
        r.selected->setVisible(available);
        r.selected->setChecked(index == model_->selectedCursor());
        if (r.shape) {
            QSignalBlocker b2(r.shape);
            r.shape->setVisible(available);
            r.shape->setCurrentIndex(int(model_->cursor(index).shape));
        }
        for (auto *label : r.readouts)
            label->setVisible(available);
    }
    updateReadouts();
}

void CursorDock::updateReadouts()
{
    using processing::CursorShape;
    for (int index = 0; index < processing::CURSOR_COUNT; index++) {
        Row &r = rows_[index];
        const auto &c = model_->cursor(index);
        QString text[Readouts];
        if (scales_[index].valid && cursorAvailable(index)) {
            auto m = processing::cursorReadout(c, scales_[index]);
            bool spectrum = processing::isSpectrumCursor(index);
            // The math channel in its own unit; levels are dBV only of volts.
            const QString unit = processing::cursorChannel(index) == processing::MATH_TRACE
                                     ? QString::fromUtf8(processing::mathUnit(model_->scope().math.operation))
                                     : QStringLiteral("V");
            const QString levelUnit = unit == QStringLiteral("V") ? unit : QString();
            auto x = [spectrum](double v) { return spectrum ? siFormat(v, "Hz", 4) : siFormat(v, "s", 4); };
            auto y = [spectrum, &unit](double v) {
                return spectrum ? QStringLiteral("%1 dB").arg(v, 0, 'f', 1) : siFormat(v, unit, 4);
            };
            if (processing::measuresX(c.shape)) {
                text[Dx] = x(m.dx);
                if (!spectrum)
                    text[Inverse] = m.inverse > 0 ? siFormat(m.inverse, "Hz", 5) : QStringLiteral("–");
                text[X1] = x(m.x[0]);
                text[X2] = x(m.x[1]);
            }
            if (processing::measuresY(c.shape)) {
                text[Dy] = y(m.dy);
                text[Y1] = y(m.y[0]) + (spectrum ? levelUnit : QString());
                text[Y2] = y(m.y[1]) + (spectrum ? levelUnit : QString());
            }
        }
        for (int i = 0; i < Readouts; i++)
            r.readouts[i]->setText(text[i]);
    }
}
