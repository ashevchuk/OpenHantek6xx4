// SPDX-License-Identifier: GPL-3.0-or-later

#include "docks.h"

#include "format.h"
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
#include <QRadioButton>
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

ResultDocks addDocks(QMainWindow *window, SettingsModel *model)
{
    window->addDockWidget(Qt::RightDockWidgetArea, new ChannelDock(model, window));
    window->addDockWidget(Qt::RightDockWidgetArea, new HorizontalDock(model, window));
    auto *trigger = new TriggerDock(model, window);
    auto *spectrum = new SpectrumDock(model, window);
    window->addDockWidget(Qt::RightDockWidgetArea, trigger);
    window->addDockWidget(Qt::RightDockWidgetArea, spectrum);
    // The spectrum settings share a tab with the trigger to keep the
    // column short enough for small screens.
    window->tabifyDockWidget(trigger, spectrum);
    trigger->raise();
    // The right column keeps its full height; measurements go below the screen.
    window->setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
    auto *measurements = new MeasurementsDock(model, window);
    auto *cursors = new CursorDock(model, window);
    window->addDockWidget(Qt::BottomDockWidgetArea, measurements);
    window->addDockWidget(Qt::BottomDockWidgetArea, cursors);
    window->tabifyDockWidget(measurements, cursors);
    measurements->raise();
    return {measurements, cursors};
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

SpectrumDock::SpectrumDock(SettingsModel *model, QWidget *parent)
    : QDockWidget(tr("Spectrum"), parent), model_(model)
{
    setObjectName("spectrumDock");
    auto *layout = new QFormLayout;
    auto *channels = new QHBoxLayout;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        shown_[ch] = new QCheckBox(tr("CH%1").arg(ch + 1));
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
    dbPerDiv_->setToolTip(tr("0 dBV (1 V rms) is at the top of the screen"));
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
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        QSignalBlocker b(shown_[ch]);
        shown_[ch]->setChecked(s.spectrum[ch]);
        shown_[ch]->setEnabled(s.channels[ch].enabled);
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

enum Column { Channel, Vpp, Min, Max, Dc, Ac, Rms, Dbv, Frequency, Period, Duty, PlusWidth, MinusWidth, Thd, Columns };

QString orDash(double v, const std::function<QString(double)> &format)
{
    return std::isnan(v) || std::isinf(v) ? QStringLiteral("–") : format(v);
}

} // namespace

MeasurementsDock::MeasurementsDock(SettingsModel *model, QWidget *parent)
    : QDockWidget(tr("Measurements"), parent), model_(model)
{
    setObjectName("measurementsDock");
    table_ = new QTableWidget(h6xx4::CHANNELS, Columns, this);
    table_->setHorizontalHeaderLabels({tr("Channel"), tr("Vpp"), tr("Min"), tr("Max"), tr("DC"), tr("AC rms"),
                                       tr("RMS"), tr("dBV"), tr("Frequency"), tr("Period"), tr("Duty"),
                                       tr("+Width"), tr("−Width"), tr("THD")});
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    for (int r = 0; r < h6xx4::CHANNELS; r++)
        for (int c = 0; c < Columns; c++) {
            auto *item = new QTableWidgetItem;
            item->setTextAlignment(c == Channel ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignRight | Qt::AlignVCenter);
            table_->setItem(r, c, item);
        }
    setWidget(table_);
}

void MeasurementsDock::showMeasurements(const std::array<processing::Measurements, h6xx4::CHANNELS> &all)
{
    auto volts = [](double v) { return siFormat(v, "V", 4); };
    auto seconds = [](double v) { return siFormat(v, "s", 4); };
    auto percent = [](double v) { return QStringLiteral("%1 %").arg(v * 100, 0, 'f', 1); };
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        const auto &m = all[ch];
        table_->setRowHidden(ch, !m.valid);
        if (!m.valid)
            continue;
        QString text[Columns];
        text[Channel] = tr("CH%1").arg(ch + 1) + (m.clipped ? tr(" (clipped)") : QString());
        text[Vpp] = volts(m.vpp);
        text[Min] = volts(m.vmin);
        text[Max] = volts(m.vmax);
        text[Dc] = volts(m.dc);
        text[Ac] = volts(m.ac);
        text[Rms] = volts(m.rms);
        text[Dbv] = orDash(m.dbv, [](double v) { return QStringLiteral("%1").arg(v, 0, 'f', 1); });
        text[Frequency] = orDash(m.frequency, [](double v) { return siFormat(v, "Hz", 5); });
        text[Period] = orDash(m.period, seconds);
        text[Duty] = orDash(m.duty, percent);
        text[PlusWidth] = orDash(m.pulse_positive, seconds);
        text[MinusWidth] = orDash(m.pulse_negative, seconds);
        text[Thd] = orDash(m.thd, percent);
        for (int c = 0; c < Columns; c++)
            table_->item(ch, c)->setText(text[c]);
        table_->item(ch, Channel)->setForeground(model_->color(ch));
    }
}

CursorDock::CursorDock(SettingsModel *model, QWidget *parent) : QDockWidget(tr("Cursors"), parent), model_(model)
{
    setObjectName("cursorDock");
    auto *layout = new QGridLayout;
    const QString headers[] = {tr("Mouse"), tr("Cursor"), tr("Δt"), tr("1/Δt"), tr("ΔV"),
                               tr("t1"),    tr("t2"),     tr("V1"), tr("V2")};
    int col = 0;
    for (const auto &h : headers) {
        auto *label = new QLabel(h);
        label->setAlignment(col < 2 ? Qt::AlignLeft : Qt::AlignRight);
        layout->addWidget(label, 0, col++);
    }
    auto *group = new QButtonGroup(this);
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        Row &r = rows_[ch];
        r.selected = new QRadioButton(tr("CH%1").arg(ch + 1));
        r.selected->setToolTip(tr("Drag this channel's cursor with the mouse on the screen"));
        group->addButton(r.selected, ch);
        r.shape = new QComboBox;
        r.shape->addItems({tr("Off"), tr("Time"), tr("Voltage"), tr("Time and voltage")});
        r.shape->setToolTip(tr("Markers: vertical lines for time, horizontal lines for voltage"));
        layout->addWidget(r.selected, ch + 1, 0);
        layout->addWidget(r.shape, ch + 1, 1);
        for (int i = 0; i < Readouts; i++) {
            r.readouts[i] = new QLabel;
            r.readouts[i]->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            r.readouts[i]->setMinimumWidth(r.readouts[i]->fontMetrics().horizontalAdvance("-888.88 mV"));
            layout->addWidget(r.readouts[i], ch + 1, 2 + i);
        }
        connect(r.selected, &QRadioButton::toggled, this, [this, ch](bool on) {
            if (on)
                model_->selectCursor(ch);
        });
        connect(r.shape, &QComboBox::currentIndexChanged, this, [this, ch](int i) {
            if (i < 0)
                return;
            auto c = model_->cursor(ch);
            c.shape = processing::CursorShape(i);
            model_->setCursor(ch, c);
            if (c.shape != processing::CursorShape::Off)
                model_->selectCursor(ch);
        });
    }
    layout->setHorizontalSpacing(READOUT_SPACING);
    layout->setRowStretch(h6xx4::CHANNELS + 1, 1);
    layout->setColumnStretch(Readouts + 2, 1);
    dockBody(this, layout);
    connect(model_, &SettingsModel::changed, this, &CursorDock::updateFromModel);
    connect(model_, &SettingsModel::cursorsChanged, this, &CursorDock::updateFromModel);
    connect(model_, &SettingsModel::colorsChanged, this, &CursorDock::updateColors);
    updateColors();
    updateFromModel();
}

void CursorDock::showScales(const std::array<processing::CursorScale, h6xx4::CHANNELS> &scales)
{
    scales_ = scales;
    updateReadouts();
}

void CursorDock::updateColors()
{
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        QPalette p = rows_[ch].selected->palette();
        p.setColor(QPalette::WindowText, model_->color(ch));
        p.setColor(QPalette::ButtonText, model_->color(ch));
        rows_[ch].selected->setPalette(p);
    }
}

void CursorDock::updateFromModel()
{
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        Row &r = rows_[ch];
        QSignalBlocker b1(r.selected), b2(r.shape);
        bool enabled = model_->scope().channels[ch].enabled;
        r.selected->setEnabled(enabled);
        r.shape->setEnabled(enabled);
        r.selected->setChecked(ch == model_->selectedCursor());
        r.shape->setCurrentIndex(int(model_->cursor(ch).shape));
    }
    updateReadouts();
}

void CursorDock::updateReadouts()
{
    using processing::CursorShape;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        Row &r = rows_[ch];
        const auto &c = model_->cursor(ch);
        QString text[Readouts];
        if (scales_[ch].valid && model_->scope().channels[ch].enabled) {
            auto m = processing::cursorReadout(c, scales_[ch]);
            auto seconds = [](double v) { return siFormat(v, "s", 4); };
            auto volts = [](double v) { return siFormat(v, "V", 4); };
            if (c.shape == CursorShape::Time || c.shape == CursorShape::Both) {
                text[Dt] = seconds(m.dt);
                text[Frequency] = m.frequency > 0 ? siFormat(m.frequency, "Hz", 5) : QStringLiteral("–");
                text[T1] = seconds(m.t[0]);
                text[T2] = seconds(m.t[1]);
            }
            if (c.shape == CursorShape::Voltage || c.shape == CursorShape::Both) {
                text[Dv] = volts(m.dv);
                text[V1] = volts(m.v[0]);
                text[V2] = volts(m.v[1]);
            }
        }
        for (int i = 0; i < Readouts; i++)
            r.readouts[i]->setText(text[i]);
    }
}
