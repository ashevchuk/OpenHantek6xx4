// SPDX-License-Identifier: GPL-3.0-or-later

#include "docks.h"

#include "format.h"
#include "settingsmodel.h"
#include "widgets/colorbox.h"

#include <h6xx4/description.h>
#include <h6xx4/names.h>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QMainWindow>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>

#include <algorithm>
#include <cmath>

using processing::ScopeSettings;

namespace {

const auto &DEVICE = h6xx4::HANTEK_6254BD;
constexpr double DEFAULT_FIXED_RATE = 1e6; // offered when a fixed rate is first enabled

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

void addControlDocks(QMainWindow *window, SettingsModel *model)
{
    window->addDockWidget(Qt::RightDockWidgetArea, new ChannelDock(model, window));
    window->addDockWidget(Qt::RightDockWidgetArea, new HorizontalDock(model, window));
    window->addDockWidget(Qt::RightDockWidgetArea, new TriggerDock(model, window));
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

        int col = 0;
        layout->addWidget(r.enabled, ch, col++);
        layout->addWidget(r.color, ch, col++);
        layout->addWidget(r.vdiv, ch, col++);
        layout->addWidget(r.coupling, ch, col++);
        layout->addWidget(r.probe, ch, col++);
        layout->addWidget(r.bandwidthLimit, ch, col++);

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
        QSignalBlocker b1(r.enabled), b2(r.vdiv), b3(r.coupling), b4(r.probe), b5(r.bandwidthLimit);
        r.enabled->setChecked(c.enabled);
        for (int i = 0; i < h6xx4::NUM_VDIVS; i++)
            r.vdiv->setItemText(i, siFormat(vdivVolts(i) * c.probe, "V") + tr("/div"));
        r.vdiv->setCurrentIndex(c.vdiv);
        r.coupling->setCurrentIndex(c.coupling);
        r.probe->setCurrentIndex(r.probe->findData(c.probe));
        r.bandwidthLimit->setChecked(c.bandwidth_limit);
        for (QWidget *w : {static_cast<QWidget *>(r.vdiv), static_cast<QWidget *>(r.coupling),
                           static_cast<QWidget *>(r.probe), static_cast<QWidget *>(r.bandwidthLimit)})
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
    layout->addRow(tr("Sample rate"), effectiveRate_);
    layout->addRow(tr("Record length"), recordLength_);
    layout->addRow(peakDetect_);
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
    connect(model_, &SettingsModel::changed, this, &HorizontalDock::updateFromModel);
    updateFromModel();
}

void HorizontalDock::updateFromModel()
{
    const auto &s = model_->scope();
    QSignalBlocker b1(timebase_), b2(fixedRate_), b3(sampleRate_), b4(recordLength_), b5(peakDetect_);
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
    slope_ = new QComboBox;
    slope_->addItems({tr("Rising"), tr("Falling")});
    level_ = new QDoubleSpinBox;
    level_->setSuffix(tr(" V"));
    level_->setDecimals(3);
    level_->setKeyboardTracking(false);
    level_->setToolTip(tr("Trigger level at the probe tip"));
    position_ = new QSpinBox;
    position_->setRange(0, 100);
    position_->setSuffix(tr(" %"));
    position_->setToolTip(tr("Part of the record before the trigger"));

    auto *layout = new QFormLayout;
    layout->addRow(tr("Mode"), sweep_);
    layout->addRow(tr("Source"), source_);
    layout->addRow(tr("Slope"), slope_);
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
    sweep_->setCurrentIndex(int(s.sweep));
    source_->setCurrentIndex(s.trigger_source);
    slope_->setCurrentIndex(s.trigger_falling ? 1 : 0);
    // The level spans the trigger source's screen, in steps of one screen code.
    double perCode = s.volts_per_div(s.trigger_source) / h6xx4::CODES_PER_DIV;
    int zero = s.channels[s.trigger_source].zero_code;
    level_->setRange(-zero * perCode, (255 - zero) * perCode);
    level_->setSingleStep(perCode);
    level_->setDecimals(std::max(3, int(std::ceil(-std::log10(perCode))) + 1));
    level_->setValue(s.trigger_volts);
    position_->setValue(s.trigger_position);
}
