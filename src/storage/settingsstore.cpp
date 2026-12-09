// SPDX-License-Identifier: GPL-3.0-or-later

#include "settingsstore.h"

#include <h6xx4/names.h>

#include <algorithm>

#include <QSettings>
#include <QString>
#include <QStringList>

namespace {

constexpr int FORMAT_VERSION = 1;

const char *SWEEP_NAMES[] = {"auto", "normal", "single"};
const char *PULSE_CONDITION_NAMES[] = {"equal", "notEqual", "longer", "shorter"};

// A QVariantMap with the QSettings interface; keys are "group/key" in both.
struct ReadMap {
    const QVariantMap &map;
    QVariant value(const QString &key, const QVariant &fallback = {}) const { return map.value(key, fallback); }
};

struct WriteMap {
    QVariantMap &map;
    void setValue(const QString &key, const QVariant &value) { map.insert(key, value); }
};

// Keys of one group of a store.
template <class Store>
struct Group {
    Store &store;
    QString prefix;
    QVariant value(const char *key, const QVariant &fallback = {}) const
    {
        return store.value(prefix + key, fallback);
    }
    void setValue(const char *key, const QVariant &value) { store.setValue(prefix + key, value); }
};

template <class Store>
Group<Store> group(Store &store, const QString &name)
{
    return {store, name + '/'};
}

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

// Groups: "markers", "cursor1".."cursor4", "cursorMath", "spectrumCursor1"..
// "spectrumCursor4", "spectrumCursorMath".
QString cursorGroup(int index)
{
    if (index == processing::MARKERS)
        return QStringLiteral("markers");
    int ch = processing::cursorChannel(index);
    QString trace = ch == processing::MATH_TRACE ? QStringLiteral("Math") : QString::number(ch + 1);
    return processing::isSpectrumCursor(index) ? QStringLiteral("spectrumCursor%1").arg(trace)
                                               : QStringLiteral("cursor%1").arg(trace);
}

// "threshold1".."threshold4"
QByteArray thresholdKey(int channel)
{
    return QByteArray("threshold") + char('1' + channel);
}

double loadSpectrumZero(const QVariant &value)
{
    return std::clamp(value.toDouble(), -processing::DIVS_VOLTAGE / 2, processing::DIVS_VOLTAGE / 2);
}

template <class Store>
processing::ScopeSettings loadScope(Store &store)
{
    processing::ScopeSettings s;
    if (store.value("version").toInt() != FORMAT_VERSION)
        return s;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        auto &c = s.channels[ch];
        auto g = group(store, channelGroup(ch));
        c.enabled = g.value("enabled", c.enabled).toBool();
        c.vdiv = indexOrDefault(h6xx4::VDIV_NAMES, g.value("vdiv"), c.vdiv);
        c.coupling = static_cast<h6xx4::Coupling>(indexOrDefault(h6xx4::COUPLING_NAMES, g.value("coupling"), c.coupling));
        c.probe = g.value("probe", c.probe).toDouble();
        if (!(c.probe > 0))
            c.probe = 1;
        c.zero_code = std::clamp(g.value("zeroCode", c.zero_code).toInt(), 0, 255);
        c.bandwidth_limit = g.value("bandwidthLimit", c.bandwidth_limit).toBool();
        c.invert = g.value("invert", c.invert).toBool();
        s.spectrum[ch] = g.value("spectrum", false).toBool();
        s.spectrum_zero_divs[ch] = loadSpectrumZero(g.value("spectrumZero", s.spectrum_zero_divs[ch]));
    }
    auto h = group(store, "horizontal");
    s.timebase = indexOrDefault(h6xx4::TIMEBASE_NAMES, h.value("timebase"), s.timebase);
    s.sample_rate = h.value("sampleRate", s.sample_rate).toDouble();
    s.record_length = h.value("recordLength", s.record_length).toUInt();
    s.peak_detect = h.value("peakDetect", s.peak_detect).toBool();
    s.view_offset = h.value("viewOffset", s.view_offset).toDouble();
    s.average = std::clamp(h.value("average", s.average).toInt(), 1, 128);
    QString interpolation = h.value("interpolation").toString();
    for (int i = 0; i < processing::INTERPOLATION_COUNT; i++)
        if (interpolation == processing::interpolationName(processing::Interpolation(i)))
            s.interpolation = processing::Interpolation(i);
    QString format = h.value("format").toString();
    for (int i = 0; i < processing::DISPLAY_FORMAT_COUNT; i++)
        if (format == processing::displayFormatName(processing::DisplayFormat(i)))
            s.format = processing::DisplayFormat(i);
    s.xy_x = std::clamp(h.value("xyX", s.xy_x + 1).toInt() - 1, 0, h6xx4::CHANNELS - 1);
    s.xy_y = std::clamp(h.value("xyY", s.xy_y + 1).toInt() - 1, 0, h6xx4::CHANNELS - 1);
    auto t = group(store, "trigger");
    s.trigger_source = std::clamp(t.value("source", s.trigger_source + 1).toInt() - 1, 0, h6xx4::CHANNELS - 1);
    s.trigger_falling = t.value("slope", "rising").toString() == "falling";
    s.trigger_volts = t.value("level", s.trigger_volts).toDouble();
    s.trigger_position = std::clamp(t.value("position", s.trigger_position).toInt(), 0, 100);
    s.trigger_type = t.value("type", "edge").toString() == "pulse" ? processing::TriggerType::PulseWidth
                                                                   : processing::TriggerType::Edge;
    double width = t.value("pulseWidth", s.pulse_width).toDouble();
    if (width > 0)
        s.pulse_width = width;
    QString condition = t.value("pulseCondition", "equal").toString();
    for (int i = 0; i < 4; i++)
        if (condition == PULSE_CONDITION_NAMES[i])
            s.pulse_condition = uint8_t(i);
    s.pulse_positive = t.value("pulsePolarity", "positive").toString() != "negative";
    QString sweep = t.value("sweep", "auto").toString();
    for (int i = 0; i < 3; i++)
        if (sweep == SWEEP_NAMES[i])
            s.sweep = static_cast<processing::Sweep>(i);
    auto sp = group(store, "spectrum");
    double dbPerDiv = sp.value("dbPerDiv", s.spectrum_db_per_div).toDouble();
    if (dbPerDiv > 0)
        s.spectrum_db_per_div = dbPerDiv;
    s.spectrum_hz_per_div = std::max(0.0, sp.value("hzPerDiv", 0.0).toDouble());
    QString window = sp.value("window").toString();
    for (int i = 0; i < processing::WINDOW_FUNCTION_COUNT; i++)
        if (window == processing::windowFunctionName(processing::WindowFunction(i)))
            s.window_function = processing::WindowFunction(i);
    auto m = group(store, "math");
    s.math.enabled = m.value("enabled", s.math.enabled).toBool();
    s.math.source_a = std::clamp(m.value("sourceA", s.math.source_a + 1).toInt() - 1, 0, h6xx4::CHANNELS - 1);
    s.math.source_b = std::clamp(m.value("sourceB", s.math.source_b + 1).toInt() - 1, 0, h6xx4::CHANNELS - 1);
    QString operation = m.value("operation").toString();
    for (int i = 0; i < processing::MATH_OPERATION_COUNT; i++)
        if (operation == processing::mathOperationName(processing::MathOperation(i)))
            s.math.operation = processing::MathOperation(i);
    double scale = m.value("scale", s.math.scale).toDouble();
    if (scale > 0)
        s.math.scale = scale;
    s.math.zero_divs = std::clamp(m.value("zero", s.math.zero_divs).toDouble(), -processing::DIVS_VOLTAGE / 2,
                                  processing::DIVS_VOLTAGE / 2);
    s.spectrum[processing::MATH_TRACE] = m.value("spectrum", false).toBool();
    auto d = group(store, "decode");
    s.decode.protocol = d.value("protocol").toString().toStdString();
    // "id=value" entries; the value may hold '=' itself.
    for (const QString &entry : d.value("channels").toStringList()) {
        int eq = entry.indexOf('=');
        int ch = eq > 0 ? entry.mid(eq + 1).toInt() - 1 : -1;
        if (ch >= 0 && ch < h6xx4::CHANNELS)
            s.decode.channels[entry.left(eq).toStdString()] = ch;
    }
    for (const QString &entry : d.value("options").toStringList()) {
        int eq = entry.indexOf('=');
        if (eq > 0)
            s.decode.options[entry.left(eq).toStdString()] = entry.mid(eq + 1).toStdString();
    }
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        s.decode.threshold[ch] = d.value(thresholdKey(ch).constData(), s.decode.threshold[ch]).toDouble();
    s.spectrum_zero_divs[processing::MATH_TRACE] =
        loadSpectrumZero(m.value("spectrumZero", s.spectrum_zero_divs[processing::MATH_TRACE]));
    return s;
}

template <class Store>
void saveScope(Store &store, const processing::ScopeSettings &s)
{
    store.setValue("version", FORMAT_VERSION);
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        const auto &c = s.channels[ch];
        auto g = group(store, channelGroup(ch));
        g.setValue("enabled", c.enabled);
        g.setValue("vdiv", QString::fromUtf8(h6xx4::VDIV_NAMES[c.vdiv].data()));
        g.setValue("coupling", QString::fromUtf8(h6xx4::COUPLING_NAMES[c.coupling].data()));
        g.setValue("probe", c.probe);
        g.setValue("zeroCode", c.zero_code);
        g.setValue("bandwidthLimit", c.bandwidth_limit);
        g.setValue("invert", c.invert);
        g.setValue("spectrum", s.spectrum[ch]);
        g.setValue("spectrumZero", s.spectrum_zero_divs[ch]);
    }
    auto h = group(store, "horizontal");
    h.setValue("timebase", QString::fromUtf8(h6xx4::TIMEBASE_NAMES[s.timebase].data()));
    h.setValue("sampleRate", s.sample_rate);
    h.setValue("recordLength", s.record_length);
    h.setValue("peakDetect", s.peak_detect);
    h.setValue("viewOffset", s.view_offset);
    h.setValue("average", s.average);
    h.setValue("interpolation", processing::interpolationName(s.interpolation));
    h.setValue("format", processing::displayFormatName(s.format));
    h.setValue("xyX", s.xy_x + 1);
    h.setValue("xyY", s.xy_y + 1);
    auto t = group(store, "trigger");
    t.setValue("source", s.trigger_source + 1);
    t.setValue("slope", s.trigger_falling ? "falling" : "rising");
    t.setValue("level", s.trigger_volts);
    t.setValue("position", s.trigger_position);
    t.setValue("sweep", SWEEP_NAMES[static_cast<int>(s.sweep)]);
    t.setValue("type", s.trigger_type == processing::TriggerType::PulseWidth ? "pulse" : "edge");
    t.setValue("pulseWidth", s.pulse_width);
    t.setValue("pulseCondition", PULSE_CONDITION_NAMES[s.pulse_condition & 3]);
    t.setValue("pulsePolarity", s.pulse_positive ? "positive" : "negative");
    auto m = group(store, "math");
    m.setValue("enabled", s.math.enabled);
    m.setValue("sourceA", s.math.source_a + 1);
    m.setValue("sourceB", s.math.source_b + 1);
    m.setValue("operation", processing::mathOperationName(s.math.operation));
    m.setValue("scale", s.math.scale);
    m.setValue("zero", s.math.zero_divs);
    m.setValue("spectrum", s.spectrum[processing::MATH_TRACE]);
    m.setValue("spectrumZero", s.spectrum_zero_divs[processing::MATH_TRACE]);
    auto d = group(store, "decode");
    d.setValue("protocol", QString::fromStdString(s.decode.protocol));
    QStringList channels, options;
    for (const auto &[id, ch] : s.decode.channels)
        channels << QStringLiteral("%1=%2").arg(QString::fromStdString(id)).arg(ch + 1);
    for (const auto &[id, value] : s.decode.options)
        options << QString::fromStdString(id) + '=' + QString::fromStdString(value);
    d.setValue("channels", channels);
    d.setValue("options", options);
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        d.setValue(thresholdKey(ch).constData(), s.decode.threshold[ch]);
    auto sp = group(store, "spectrum");
    sp.setValue("dbPerDiv", s.spectrum_db_per_div);
    sp.setValue("hzPerDiv", s.spectrum_hz_per_div);
    sp.setValue("window", processing::windowFunctionName(s.window_function));
}

} // namespace

processing::ScopeSettings loadScopeSettings(QSettings &store)
{
    return loadScope(store);
}

void saveScopeSettings(QSettings &store, const processing::ScopeSettings &s)
{
    saveScope(store, s);
}

processing::ScopeSettings scopeSettingsFromMap(const QVariantMap &map)
{
    const ReadMap store{map};
    return loadScope(store);
}

QVariantMap scopeSettingsToMap(const processing::ScopeSettings &s)
{
    QVariantMap map;
    WriteMap store{map};
    saveScope(store, s);
    return map;
}

processing::Cursors loadCursors(QSettings &store)
{
    auto cursors = processing::defaultCursors();
    if (store.value("version").toInt() != FORMAT_VERSION)
        return cursors;
    const double halfWidth = processing::DIVS_TIME / 2, halfHeight = processing::DIVS_VOLTAGE / 2;
    for (int index = 0; index < processing::CURSOR_COUNT; index++) {
        auto &c = cursors[index];
        auto g = group(store, cursorGroup(index));
        QString shape = g.value("shape").toString();
        if (index != processing::MARKERS) // the markers always measure time
            for (int i = 0; i < processing::CURSOR_SHAPE_COUNT; i++)
                if (shape == processing::cursorShapeName(processing::CursorShape(i)))
                    c.shape = processing::CursorShape(i);
        for (int i = 0; i < 2; i++) {
            QByteArray x = QByteArray("x") + char('1' + i), y = QByteArray("y") + char('1' + i);
            c.x[i] = std::clamp(g.value(x.constData(), c.x[i]).toDouble(), -halfWidth, halfWidth);
            c.y[i] = std::clamp(g.value(y.constData(), c.y[i]).toDouble(), -halfHeight, halfHeight);
        }
    }
    return cursors;
}

void saveCursors(QSettings &store, const processing::Cursors &cursors)
{
    for (int index = 0; index < processing::CURSOR_COUNT; index++) {
        const auto &c = cursors[index];
        auto g = group(store, cursorGroup(index));
        if (index != processing::MARKERS)
            g.setValue("shape", processing::cursorShapeName(c.shape));
        for (int i = 0; i < 2; i++) {
            QByteArray x = QByteArray("x") + char('1' + i), y = QByteArray("y") + char('1' + i);
            g.setValue(x.constData(), c.x[i]);
            if (index != processing::MARKERS)
                g.setValue(y.constData(), c.y[i]);
        }
    }
}

namespace {

const char *GENERATOR_MODE_NAMES[] = {"shape", "arbitrary"};
const char *MODULATION_NAMES[] = {"none", "am", "fm"};

template <size_t N>
int nameIndex(const char *const (&names)[N], const QVariant &value, int fallback)
{
    for (size_t i = 0; i < N; i++)
        if (value.toString() == QLatin1String(names[i]))
            return static_cast<int>(i);
    return fallback;
}

} // namespace

processing::GeneratorSettings loadGeneratorSettings(QSettings &store)
{
    using processing::GeneratorSettings;
    const GeneratorSettings defaults;
    if (store.value("version").toInt() != FORMAT_VERSION)
        return defaults;
    auto g = group(store, QStringLiteral("generator"));
    GeneratorSettings s;
    s.mode = processing::GeneratorMode(nameIndex(GENERATOR_MODE_NAMES, g.value("mode"), int(defaults.mode)));
    s.shape.kind = h6xx4::dds::shape_from_name(g.value("shape").toString().toStdString()).value_or(defaults.shape.kind);
    s.shape.phase = g.value("phase", defaults.shape.phase).toDouble();
    s.shape.duty = g.value("duty", defaults.shape.duty).toDouble();
    s.shape.rise = g.value("rise", defaults.shape.rise).toDouble();
    s.shape.high = g.value("high", defaults.shape.high).toDouble();
    s.shape.fall = g.value("fall", defaults.shape.fall).toDouble();
    s.shape.exponent_rise = g.value("exponentRise", defaults.shape.exponent_rise).toBool();
    s.frequency = g.value("frequency", defaults.frequency).toDouble();
    s.amplitude = g.value("amplitude", defaults.amplitude).toDouble();
    s.offset = g.value("offset", defaults.offset).toDouble();
    s.burst = g.value("burst", defaults.burst).toBool();
    s.cycles = g.value("cycles", defaults.cycles).toInt();
    s.modulation = processing::Modulation(nameIndex(MODULATION_NAMES, g.value("modulation"), int(defaults.modulation)));
    s.am_depth = g.value("amDepth", defaults.am_depth).toDouble();
    s.fm_deviation = g.value("fmDeviation", defaults.fm_deviation).toDouble();
    s.mod_frequency = g.value("modFrequency", defaults.mod_frequency).toDouble();
    s.mod_source = std::clamp(g.value("modSource", defaults.mod_source).toInt(), processing::INTERNAL_MODULATION,
                              h6xx4::CHANNELS - 1);
    s.sweep = g.value("sweep", defaults.sweep).toBool();
    s.sweep_start = g.value("sweepStart", defaults.sweep_start).toDouble();
    s.sweep_stop = g.value("sweepStop", defaults.sweep_stop).toDouble();
    s.sweep_steps = g.value("sweepSteps", defaults.sweep_steps).toInt();
    s.sweep_step_ms = g.value("sweepStepMs", defaults.sweep_step_ms).toDouble();
    s.sweep_log = g.value("sweepLog", defaults.sweep_log).toBool();
    s.output = false;
    if (s.mode == processing::GeneratorMode::Arbitrary)
        s.mode = processing::GeneratorMode::Shape;
    return processing::generatorError(s, {}).empty() ? s : defaults;
}

void saveGeneratorSettings(QSettings &store, const processing::GeneratorSettings &s)
{
    store.setValue("version", FORMAT_VERSION);
    auto g = group(store, QStringLiteral("generator"));
    g.setValue("mode", GENERATOR_MODE_NAMES[int(s.mode)]);
    g.setValue("shape", h6xx4::dds::shape_name(s.shape.kind));
    g.setValue("phase", s.shape.phase);
    g.setValue("duty", s.shape.duty);
    g.setValue("rise", s.shape.rise);
    g.setValue("high", s.shape.high);
    g.setValue("fall", s.shape.fall);
    g.setValue("exponentRise", s.shape.exponent_rise);
    g.setValue("frequency", s.frequency);
    g.setValue("amplitude", s.amplitude);
    g.setValue("offset", s.offset);
    g.setValue("burst", s.burst);
    g.setValue("cycles", s.cycles);
    g.setValue("modulation", MODULATION_NAMES[int(s.modulation)]);
    g.setValue("amDepth", s.am_depth);
    g.setValue("fmDeviation", s.fm_deviation);
    g.setValue("modFrequency", s.mod_frequency);
    g.setValue("modSource", s.mod_source);
    g.setValue("sweep", s.sweep);
    g.setValue("sweepStart", s.sweep_start);
    g.setValue("sweepStop", s.sweep_stop);
    g.setValue("sweepSteps", s.sweep_steps);
    g.setValue("sweepStepMs", s.sweep_step_ms);
    g.setValue("sweepLog", s.sweep_log);
}
