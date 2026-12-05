// SPDX-License-Identifier: GPL-3.0-or-later

#include "framefile.h"

#include "processing/traces.h"
#include "settingsstore.h"

#include <h6xx4/names.h>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTextStream>

#include <stdexcept>

namespace storage {

namespace {

const char *const FORMAT_NAME = "OpenHantek6xx4 frame";
const char *const MODEL = "Hantek 6254BD";
constexpr qint64 MAX_HEADER_BYTES = 1 << 20;

[[noreturn]] void fail(const QString &message)
{
    throw std::runtime_error(message.toStdString());
}

template <size_t N>
QJsonArray names(const std::array<std::string_view, N> &table, const std::array<uint8_t, h6xx4::CHANNELS> &indices)
{
    QJsonArray a;
    for (uint8_t i : indices)
        a.append(QString::fromUtf8(table[i].data(), int(table[i].size())));
    return a;
}

template <size_t N>
uint8_t nameIndex(const std::array<std::string_view, N> &table, const QJsonValue &value, const char *what)
{
    int i = h6xx4::name_index(table, value.toString().toStdString());
    if (i < 0)
        fail(QStringLiteral("Unknown %1 \"%2\" in the frame file.").arg(what, value.toString()));
    return uint8_t(i);
}

QJsonArray channelArray(const QJsonObject &o, const char *key)
{
    QJsonArray a = o.value(key).toArray();
    if (a.size() != h6xx4::CHANNELS)
        fail(QStringLiteral("The frame file has no %1 for all %2 channels.").arg(key).arg(h6xx4::CHANNELS));
    return a;
}

QJsonObject frameToJson(const h6xx4::Frame &f)
{
    const auto &s = f.settings;
    QJsonObject o;
    QJsonArray levels, bandwidth, samples;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        levels.append(s.level[ch]);
        bandwidth.append(s.bandwidth_limit[ch]);
        samples.append(qint64(f.codes[ch].size()));
    }
    o["mask"] = s.mask;
    o["vdiv"] = names(h6xx4::VDIV_NAMES, s.vdiv);
    o["coupling"] = names(h6xx4::COUPLING_NAMES, s.coupling);
    o["level"] = levels;
    o["timebase"] = QString::fromUtf8(h6xx4::TIMEBASE_NAMES[s.timebase].data());
    o["autoSweep"] = s.auto_sweep;
    o["slope"] = s.slope ? "falling" : "rising";
    o["triggerSource"] = s.trigger_source + 1;
    o["triggerLevel"] = s.trigger_level;
    o["triggerPosition"] = s.trigger_position;
    o["depth"] = qint64(s.depth);
    o["roll"] = s.roll;
    o["peakDetect"] = s.peak_detect;
    o["bandwidthLimit"] = bandwidth;
    o["divider"] = qint64(s.divider);
    o["pulseWidthNs"] = qint64(s.pulse_width_ns);
    o["pulseCondition"] = s.pulse_condition;
    o["pulsePositive"] = s.pulse_positive;
    o["triggered"] = f.triggered;
    o["sampleRate"] = f.sample_rate;
    o["samples"] = samples;
    return o;
}

// The frame settings and sample counts; the codes follow separately.
h6xx4::Frame frameFromJson(const QJsonObject &o, std::array<qint64, h6xx4::CHANNELS> &samples)
{
    h6xx4::Frame f;
    auto &s = f.settings;
    s.mask = uint8_t(o.value("mask").toInt());
    QJsonArray vdiv = channelArray(o, "vdiv"), coupling = channelArray(o, "coupling");
    QJsonArray level = channelArray(o, "level"), bandwidth = channelArray(o, "bandwidthLimit");
    QJsonArray counts = channelArray(o, "samples");
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        s.vdiv[ch] = nameIndex(h6xx4::VDIV_NAMES, vdiv[ch], "V/div");
        s.coupling[ch] = nameIndex(h6xx4::COUPLING_NAMES, coupling[ch], "coupling");
        s.level[ch] = uint8_t(level[ch].toInt());
        s.bandwidth_limit[ch] = bandwidth[ch].toBool();
        samples[ch] = counts[ch].toInteger(-1);
        if (samples[ch] < 0)
            fail(QStringLiteral("The frame file has an invalid sample count."));
    }
    s.timebase = nameIndex(h6xx4::TIMEBASE_NAMES, o.value("timebase"), "timebase");
    s.auto_sweep = o.value("autoSweep").toBool();
    s.slope = o.value("slope").toString() == "falling" ? 1 : 0;
    s.trigger_source = uint8_t(std::clamp(o.value("triggerSource").toInt(1) - 1, 0, h6xx4::CHANNELS - 1));
    s.trigger_level = uint8_t(o.value("triggerLevel").toInt());
    s.trigger_position = uint8_t(o.value("triggerPosition").toInt());
    s.depth = uint32_t(o.value("depth").toInteger());
    s.roll = o.value("roll").toBool();
    s.peak_detect = o.value("peakDetect").toBool();
    s.divider = uint32_t(o.value("divider").toInteger());
    s.pulse_width_ns = uint64_t(o.value("pulseWidthNs").toInteger());
    s.pulse_condition = uint8_t(o.value("pulseCondition").toInt());
    s.pulse_positive = o.value("pulsePositive").toBool(true);
    f.triggered = o.value("triggered").toBool();
    f.sample_rate = o.value("sampleRate").toDouble();
    if (!(f.sample_rate > 0))
        fail(QStringLiteral("The frame file has no sample rate."));
    return f;
}

} // namespace

void saveFrameFile(const QString &path, const FrameFile &file)
{
    QJsonObject device;
    device["model"] = MODEL;
    device["serial"] = file.serial;
    device["fpgaVersion"] = qint64(file.fpgaVersion);
    device["pcbVersion"] = file.pcbVersion;
    device["offsetsCalibrated"] = file.offsetsCalibrated;

    QJsonObject header;
    header["format"] = FORMAT_NAME;
    header["version"] = FRAME_FILE_VERSION;
    header["time"] = file.time.toUTC().toString(Qt::ISODateWithMs);
    header["device"] = device;
    header["settings"] = QJsonObject::fromVariantMap(scopeSettingsToMap(file.settings));
    header["frame"] = frameToJson(file.frame);

    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly))
        fail(QStringLiteral("Cannot write %1: %2").arg(path, out.errorString()));
    out.write(QJsonDocument(header).toJson(QJsonDocument::Compact));
    out.write("\n");
    for (const auto &codes : file.frame.codes)
        out.write(reinterpret_cast<const char *>(codes.data()), qint64(codes.size()));
    if (!out.commit())
        fail(QStringLiteral("Cannot write %1: %2").arg(path, out.errorString()));
}

FrameFile loadFrameFile(const QString &path)
{
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly))
        fail(QStringLiteral("Cannot read %1: %2").arg(path, in.errorString()));
    QByteArray line = in.readLine(MAX_HEADER_BYTES);
    QJsonParseError error;
    QJsonDocument doc = QJsonDocument::fromJson(line, &error);
    QJsonObject header = doc.object();
    if (error.error != QJsonParseError::NoError || header.value("format").toString() != FORMAT_NAME)
        fail(QStringLiteral("%1 is not an OpenHantek6xx4 frame file.").arg(path));
    int version = header.value("version").toInt();
    if (version != FRAME_FILE_VERSION)
        fail(QStringLiteral("%1 has frame file version %2; this program reads version %3.")
                 .arg(path)
                 .arg(version)
                 .arg(FRAME_FILE_VERSION));

    FrameFile file;
    QJsonObject device = header.value("device").toObject();
    file.serial = device.value("serial").toString();
    file.fpgaVersion = unsigned(device.value("fpgaVersion").toInteger());
    file.pcbVersion = device.value("pcbVersion").toString();
    file.offsetsCalibrated = device.value("offsetsCalibrated").toBool();
    file.time = QDateTime::fromString(header.value("time").toString(), Qt::ISODateWithMs);
    file.settings = scopeSettingsFromMap(header.value("settings").toObject().toVariantMap());

    std::array<qint64, h6xx4::CHANNELS> samples{};
    file.frame = frameFromJson(header.value("frame").toObject(), samples);
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        QByteArray codes = in.read(samples[ch]);
        if (codes.size() != samples[ch])
            fail(QStringLiteral("%1 is truncated: CH%2 has %3 of %4 samples.")
                     .arg(path)
                     .arg(ch + 1)
                     .arg(codes.size())
                     .arg(samples[ch]));
        file.frame.codes[ch].assign(codes.begin(), codes.end());
    }
    if (!in.atEnd())
        fail(QStringLiteral("%1 has data after the samples; it is not a valid frame file.").arg(path));
    return file;
}

void exportCsv(const QString &path, const h6xx4::Frame &frame, const processing::ScopeSettings &settings)
{
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text))
        fail(QStringLiteral("Cannot write %1: %2").arg(path, out.errorString()));
    QTextStream csv(&out);
    const auto &s = frame.settings;
    size_t rows = 0;
    csv << "\"t / s\"";
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        if (!frame.codes[ch].empty()) {
            csv << ",\"CH" << ch + 1 << " / V\"";
            rows = std::max(rows, frame.codes[ch].size());
        }
    csv << "\n";
    // Time zero: the trigger sample, or in roll mode the newest sample.
    const long zero = s.roll ? long(rows) - 1 : processing::trigger_index(s.depth, s.trigger_position, frame.sample_rate);
    for (size_t i = 0; i < rows; i++) {
        csv << QString::number((long(i) - zero) / frame.sample_rate, 'g', 10);
        for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
            const auto &codes = frame.codes[ch];
            if (codes.empty())
                continue;
            csv << ',';
            if (i < codes.size())
                csv << QString::number(h6xx4::code_to_volts(codes[i], s.level[ch], s.vdiv[ch],
                                                            float(settings.signed_probe(ch))),
                                       'g', 7);
        }
        csv << "\n";
    }
    csv.flush();
    if (!out.commit())
        fail(QStringLiteral("Cannot write %1: %2").arg(path, out.errorString()));
}

} // namespace storage
