// SPDX-License-Identifier: GPL-3.0-or-later

#include "framefile.h"

#include <QFile>
#include <QStringList>
#include <QTemporaryDir>

#include <cmath>
#include <cstdio>
#include <string>

using namespace storage;

namespace {

int failures = 0;

void check(bool ok, const std::string &what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        failures++;
    }
}

// Runs f and returns the message it throws, or "" if it does not throw.
template <class F>
std::string thrown(F f)
{
    try {
        f();
    } catch (const std::runtime_error &e) {
        return e.what();
    }
    return {};
}

bool contains(const std::string &s, const std::string &part)
{
    return s.find(part) != std::string::npos;
}

// CH1 and CH4 with distinct settings in every field, all code values.
FrameFile sample()
{
    FrameFile f;
    auto &s = f.frame.settings;
    s.mask = 0b1001;
    s.vdiv = {5, 8, 8, 7};
    s.coupling = {h6xx4::DC, h6xx4::DC, h6xx4::GND, h6xx4::AC};
    s.level = {30, 128, 128, 100};
    s.timebase = 15;
    s.auto_sweep = false;
    s.slope = 1;
    s.trigger_source = 3;
    s.trigger_level = 131;
    s.trigger_position = 20;
    s.depth = 1024;
    s.roll = false;
    s.peak_detect = true;
    s.bandwidth_limit = {false, false, false, true};
    s.divider = 12;
    s.pulse_width_ns = 100'000'000;
    s.pulse_condition = h6xx4::PULSE_SHORTER;
    s.pulse_positive = false;
    f.frame.triggered = true;
    f.frame.sample_rate = 1.25e6 / 3;
    for (int ch : {0, 3}) {
        f.frame.codes[ch].resize(s.depth);
        for (uint32_t i = 0; i < s.depth; i++)
            f.frame.codes[ch][i] = uint8_t((i * (ch + 7)) % 256);
    }
    f.settings.channels[0] = {true, 5, h6xx4::DC, 10, 30, false};
    f.settings.channels[3] = {true, 7, h6xx4::AC, 100, 100, true};
    f.settings.timebase = 15;
    f.settings.trigger_source = 3;
    f.settings.trigger_falling = true;
    f.settings.trigger_volts = 1.234;
    f.settings.trigger_position = 20;
    f.settings.sweep = processing::Sweep::Normal;
    f.settings.trigger_type = processing::TriggerType::PulseWidth;
    f.settings.pulse_width = 0.1;
    f.settings.pulse_condition = h6xx4::PULSE_SHORTER;
    f.settings.pulse_positive = false;
    f.settings.peak_detect = true;
    f.settings.record_length = 1024;
    f.settings.spectrum[3] = true;
    f.settings.spectrum_hz_per_div = 2000;
    f.settings.window_function = processing::WindowFunction::Blackman;
    f.settings.math = {true, 3, 0, processing::MathOperation::Divide, 0.2, -1.5};
    f.settings.spectrum[processing::MATH_TRACE] = true;
    f.settings.spectrum_zero_divs = {4, 3, 2, -1.25, 0.5};
    f.settings.format = processing::DisplayFormat::XYDots;
    f.settings.xy_x = 3;
    f.settings.xy_y = 0;
    f.settings.decode.protocol = "uart";
    f.settings.decode.channels = {{"rx", 3}, {"tx", 0}};
    f.settings.decode.options = {{"baudrate", "9600"}, {"format", "ascii"}, {"odd", "a=b"}};
    f.settings.decode.threshold = {1.4, 0.8, 2.5, -1.25};
    f.serial = "64D00335";
    f.fpgaVersion = 0xd001;
    f.pcbVersion = "V1.06";
    f.offsetsCalibrated = true;
    f.time = QDateTime::fromString("2026-12-05T14:15:16.789Z", Qt::ISODateWithMs);
    return f;
}

bool sameSettings(const processing::ScopeSettings &a, const processing::ScopeSettings &b)
{
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        const auto &x = a.channels[ch], &y = b.channels[ch];
        if (x.enabled != y.enabled || x.vdiv != y.vdiv || x.coupling != y.coupling || x.probe != y.probe
            || x.zero_code != y.zero_code || x.bandwidth_limit != y.bandwidth_limit || a.spectrum[ch] != b.spectrum[ch])
            return false;
    }
    return a.timebase == b.timebase && a.sample_rate == b.sample_rate && a.record_length == b.record_length
           && a.peak_detect == b.peak_detect && a.trigger_source == b.trigger_source
           && a.trigger_falling == b.trigger_falling && a.trigger_volts == b.trigger_volts
           && a.trigger_position == b.trigger_position && a.sweep == b.sweep && a.trigger_type == b.trigger_type
           && a.pulse_width == b.pulse_width && a.pulse_condition == b.pulse_condition
           && a.pulse_positive == b.pulse_positive
           && a.spectrum_db_per_div == b.spectrum_db_per_div && a.spectrum_hz_per_div == b.spectrum_hz_per_div
           && a.window_function == b.window_function && a.math == b.math && a.spectrum == b.spectrum
           && a.spectrum_zero_divs == b.spectrum_zero_divs && a.format == b.format && a.xy_x == b.xy_x
           && a.xy_y == b.xy_y && a.decode == b.decode;
}

bool sameDeviceSettings(const h6xx4::Settings &a, const h6xx4::Settings &b)
{
    return a.mask == b.mask && a.vdiv == b.vdiv && a.coupling == b.coupling && a.level == b.level
           && a.timebase == b.timebase && a.auto_sweep == b.auto_sweep && a.slope == b.slope
           && a.trigger_source == b.trigger_source && a.trigger_level == b.trigger_level
           && a.trigger_position == b.trigger_position && a.depth == b.depth && a.roll == b.roll
           && a.peak_detect == b.peak_detect && a.bandwidth_limit == b.bandwidth_limit && a.divider == b.divider
           && a.pulse_width_ns == b.pulse_width_ns && a.pulse_condition == b.pulse_condition
           && a.pulse_positive == b.pulse_positive;
}

void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(data) == data.size(), "write test file");
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    check(f.open(QIODevice::ReadOnly), "read test file");
    return f.readAll();
}

} // namespace

int main()
{
    QTemporaryDir dir;
    check(dir.isValid(), "temporary directory");
    const QString path = dir.filePath("frame.h6x4");

    // Round trip: every field comes back unchanged.
    auto original = sample();
    saveFrameFile(path, original);
    FrameFile loaded;
    std::string error = thrown([&] { loaded = loadFrameFile(path); });
    check(error.empty(), "load the saved file: " + error);
    check(loaded.frame.codes == original.frame.codes, "codes unchanged");
    check(sameDeviceSettings(loaded.frame.settings, original.frame.settings), "device settings unchanged");
    check(loaded.frame.triggered == original.frame.triggered, "triggered unchanged");
    check(loaded.frame.sample_rate == original.frame.sample_rate, "sample rate unchanged (bit for bit)");
    check(sameSettings(loaded.settings, original.settings), "scope settings unchanged");
    check(loaded.serial == original.serial && loaded.fpgaVersion == original.fpgaVersion
              && loaded.pcbVersion == original.pcbVersion && loaded.offsetsCalibrated,
          "device information unchanged");
    check(loaded.time == original.time, "time unchanged");

    // The header is one JSON line, the codes follow: 2 channels x 1024 samples.
    QByteArray bytes = readFile(path);
    int newline = bytes.indexOf('\n');
    check(newline > 0 && bytes.size() - newline - 1 == 2 * 1024, "one header line, then the codes");
    check(bytes.left(newline).contains("\"vdiv\":[\"100mV\""), "settings by name in the header");

    // Other versions are refused with a clear message.
    for (int version : {0, 2}) {
        QByteArray other = bytes;
        other.replace("\"version\":1", QByteArray("\"version\":") + QByteArray::number(version));
        writeFile(dir.filePath("other.h6x4"), other);
        error = thrown([&] { loadFrameFile(dir.filePath("other.h6x4")); });
        check(contains(error, "version " + std::to_string(version)) && contains(error, "reads version 1"),
              "version " + std::to_string(version) + " refused: " + error);
    }

    // A truncated file names the channel and the missing samples.
    writeFile(dir.filePath("short.h6x4"), bytes.left(bytes.size() - 10));
    error = thrown([&] { loadFrameFile(dir.filePath("short.h6x4")); });
    check(contains(error, "truncated") && contains(error, "CH4 has 1014 of 1024"), "truncated file: " + error);

    // Something else entirely.
    writeFile(dir.filePath("text.h6x4"), "t,CH1\n0,1\n");
    error = thrown([&] { loadFrameFile(dir.filePath("text.h6x4")); });
    check(contains(error, "not an OpenHantek6xx4 frame file"), "foreign file: " + error);

    // CSV: time from the trigger sample (20 % of 1024 = 204), volts at the
    // probe tip as the device library computes them.
    const QString csvPath = dir.filePath("frame.csv");
    exportCsv(csvPath, original.frame, original.settings);
    QStringList lines = QString::fromUtf8(readFile(csvPath)).split('\n', Qt::SkipEmptyParts);
    check(lines.size() == 1 + 1024, "CSV: header and one line per sample");
    check(lines.value(0) == "\"t / s\",\"CH1 / V\",\"CH4 / V\"", "CSV header: " + lines.value(0).toStdString());
    bool ok = true;
    for (int i = 0; i < 1024 && ok; i++) {
        QStringList cells = lines.value(i + 1).split(',');
        double t = (i - 204) / original.frame.sample_rate;
        ok = cells.size() == 3 && std::fabs(cells[0].toDouble() - t) <= 1e-9 * std::max(1.0, std::fabs(t)) + 1e-15;
        int col = 1;
        for (int ch : {0, 3}) {
            const auto &s = original.frame.settings;
            double v = h6xx4::code_to_volts(original.frame.codes[ch][i], s.level[ch], s.vdiv[ch],
                                            float(original.settings.channels[ch].probe));
            ok = ok && std::fabs(cells.value(col++).toDouble() - v) <= 1e-6 * std::max(1.0, std::fabs(v));
        }
        if (!ok)
            std::printf("CSV line %d: %s\n", i + 1, lines.value(i + 1).toUtf8().constData());
    }
    check(ok, "CSV values match the frame");

    if (failures == 0)
        std::printf("ok\n");
    return failures ? 1 : 0;
}
