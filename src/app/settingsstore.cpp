// SPDX-License-Identifier: GPL-3.0-or-later

#include "settingsstore.h"

#include <h6xx4/names.h>

#include <algorithm>

#include <QSettings>
#include <QString>

namespace {

constexpr int FORMAT_VERSION = 1;

const char *SWEEP_NAMES[] = {"auto", "normal", "single"};

template <size_t N>
int indexOrDefault(const std::array<std::string_view, N> &names, const QVariant &value, int fallback)
{
    if (!value.isValid())
        return fallback;
    int i = h6xx4::name_index(names, value.toString().toStdString());
    return i < 0 ? fallback : i;
}

QString channelGroup(int ch)
{
    return QStringLiteral("channel%1").arg(ch + 1);
}

} // namespace

processing::ScopeSettings loadScopeSettings(QSettings &store)
{
    processing::ScopeSettings s;
    if (store.value("version").toInt() != FORMAT_VERSION)
        return s;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        auto &c = s.channels[ch];
        store.beginGroup(channelGroup(ch));
        c.enabled = store.value("enabled", c.enabled).toBool();
        c.vdiv = indexOrDefault(h6xx4::VDIV_NAMES, store.value("vdiv"), c.vdiv);
        c.coupling = static_cast<h6xx4::Coupling>(
            indexOrDefault(h6xx4::COUPLING_NAMES, store.value("coupling"), c.coupling));
        c.probe = store.value("probe", c.probe).toDouble();
        if (!(c.probe > 0))
            c.probe = 1;
        c.zero_code = std::clamp(store.value("zeroCode", c.zero_code).toInt(), 0, 255);
        c.bandwidth_limit = store.value("bandwidthLimit", c.bandwidth_limit).toBool();
        s.spectrum[ch] = store.value("spectrum", false).toBool();
        store.endGroup();
    }
    store.beginGroup("horizontal");
    s.timebase = indexOrDefault(h6xx4::TIMEBASE_NAMES, store.value("timebase"), s.timebase);
    s.sample_rate = store.value("sampleRate", s.sample_rate).toDouble();
    s.record_length = store.value("recordLength", s.record_length).toUInt();
    s.peak_detect = store.value("peakDetect", s.peak_detect).toBool();
    store.endGroup();
    store.beginGroup("trigger");
    s.trigger_source = std::clamp(store.value("source", s.trigger_source + 1).toInt() - 1, 0, h6xx4::CHANNELS - 1);
    s.trigger_falling = store.value("slope", "rising").toString() == "falling";
    s.trigger_volts = store.value("level", s.trigger_volts).toDouble();
    s.trigger_position = std::clamp(store.value("position", s.trigger_position).toInt(), 0, 100);
    QString sweep = store.value("sweep", "auto").toString();
    for (int i = 0; i < 3; i++)
        if (sweep == SWEEP_NAMES[i])
            s.sweep = static_cast<processing::Sweep>(i);
    store.endGroup();
    store.beginGroup("spectrum");
    double dbPerDiv = store.value("dbPerDiv", s.spectrum_db_per_div).toDouble();
    if (dbPerDiv > 0)
        s.spectrum_db_per_div = dbPerDiv;
    s.spectrum_hz_per_div = std::max(0.0, store.value("hzPerDiv", 0.0).toDouble());
    QString window = store.value("window").toString();
    for (int i = 0; i < processing::WINDOW_FUNCTION_COUNT; i++)
        if (window == processing::windowFunctionName(processing::WindowFunction(i)))
            s.window_function = processing::WindowFunction(i);
    store.endGroup();
    return s;
}

void saveScopeSettings(QSettings &store, const processing::ScopeSettings &s)
{
    store.setValue("version", FORMAT_VERSION);
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        const auto &c = s.channels[ch];
        store.beginGroup(channelGroup(ch));
        store.setValue("enabled", c.enabled);
        store.setValue("vdiv", QString::fromUtf8(h6xx4::VDIV_NAMES[c.vdiv].data()));
        store.setValue("coupling", QString::fromUtf8(h6xx4::COUPLING_NAMES[c.coupling].data()));
        store.setValue("probe", c.probe);
        store.setValue("zeroCode", c.zero_code);
        store.setValue("bandwidthLimit", c.bandwidth_limit);
        store.setValue("spectrum", s.spectrum[ch]);
        store.endGroup();
    }
    store.beginGroup("horizontal");
    store.setValue("timebase", QString::fromUtf8(h6xx4::TIMEBASE_NAMES[s.timebase].data()));
    store.setValue("sampleRate", s.sample_rate);
    store.setValue("recordLength", s.record_length);
    store.setValue("peakDetect", s.peak_detect);
    store.endGroup();
    store.beginGroup("trigger");
    store.setValue("source", s.trigger_source + 1);
    store.setValue("slope", s.trigger_falling ? "falling" : "rising");
    store.setValue("level", s.trigger_volts);
    store.setValue("position", s.trigger_position);
    store.setValue("sweep", SWEEP_NAMES[static_cast<int>(s.sweep)]);
    store.endGroup();
    store.beginGroup("spectrum");
    store.setValue("dbPerDiv", s.spectrum_db_per_div);
    store.setValue("hzPerDiv", s.spectrum_hz_per_div);
    store.setValue("window", processing::windowFunctionName(s.window_function));
    store.endGroup();
}

namespace {

// Groups: "markers", "cursor1".."cursor4", "spectrumCursor1".."spectrumCursor4".
QString cursorGroup(int index)
{
    if (index == processing::MARKERS)
        return QStringLiteral("markers");
    int ch = processing::cursorChannel(index) + 1;
    return processing::isSpectrumCursor(index) ? QStringLiteral("spectrumCursor%1").arg(ch)
                                               : QStringLiteral("cursor%1").arg(ch);
}

} // namespace

processing::Cursors loadCursors(QSettings &store)
{
    auto cursors = processing::defaultCursors();
    if (store.value("version").toInt() != FORMAT_VERSION)
        return cursors;
    const double halfWidth = processing::DIVS_TIME / 2, halfHeight = processing::DIVS_VOLTAGE / 2;
    for (int index = 0; index < processing::CURSOR_COUNT; index++) {
        auto &c = cursors[index];
        store.beginGroup(cursorGroup(index));
        QString shape = store.value("shape").toString();
        if (index != processing::MARKERS) // the markers always measure time
            for (int i = 0; i < processing::CURSOR_SHAPE_COUNT; i++)
                if (shape == processing::cursorShapeName(processing::CursorShape(i)))
                    c.shape = processing::CursorShape(i);
        for (int i = 0; i < 2; i++) {
            c.x[i] = std::clamp(store.value(QStringLiteral("x%1").arg(i + 1), c.x[i]).toDouble(), -halfWidth, halfWidth);
            c.y[i] = std::clamp(store.value(QStringLiteral("y%1").arg(i + 1), c.y[i]).toDouble(), -halfHeight, halfHeight);
        }
        store.endGroup();
    }
    return cursors;
}

void saveCursors(QSettings &store, const processing::Cursors &cursors)
{
    for (int index = 0; index < processing::CURSOR_COUNT; index++) {
        const auto &c = cursors[index];
        store.beginGroup(cursorGroup(index));
        if (index != processing::MARKERS)
            store.setValue("shape", processing::cursorShapeName(c.shape));
        for (int i = 0; i < 2; i++) {
            store.setValue(QStringLiteral("x%1").arg(i + 1), c.x[i]);
            if (index != processing::MARKERS)
                store.setValue(QStringLiteral("y%1").arg(i + 1), c.y[i]);
        }
        store.endGroup();
    }
}
