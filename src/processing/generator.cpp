// SPDX-License-Identifier: GPL-3.0-or-later

#include "generator.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace processing {

namespace dds = h6xx4::dds;

namespace {

constexpr double MV_PER_V = 1000;
constexpr double MAX_VOLTS = dds::FULL_SCALE_MV / MV_PER_V;
constexpr int MAX_CYCLES = 0xFFFF + 1; // the command holds cycles - 1 in 16 bits

bool modulated(const GeneratorSettings &s)
{
    return s.modulation != Modulation::None;
}

bool internalModulation(const GeneratorSettings &s)
{
    return modulated(s) && s.mod_source == INTERNAL_MODULATION;
}

// Whether two shapes give the same samples; parameters a shape does not use are ignored.
bool sameWave(const dds::Shape &a, const dds::Shape &b)
{
    if (a.kind != b.kind || a.phase != b.phase)
        return false;
    switch (a.kind) {
    case dds::ShapeKind::Square:
    case dds::ShapeKind::Ramp:
        return a.duty == b.duty;
    case dds::ShapeKind::Trapezoid:
        return a.rise == b.rise && a.high == b.high && a.fall == b.fall;
    case dds::ShapeKind::Exponent:
        return a.exponent_rise == b.exponent_rise;
    default:
        return true;
    }
}

} // namespace

std::vector<double> parseWaveform(const std::string &text, std::string &error)
{
    std::vector<double> values;
    std::istringstream lines(text);
    int number = 0;
    for (std::string line; std::getline(lines, line);) {
        number++;
        line = line.substr(0, line.find('#'));
        std::replace(line.begin(), line.end(), ',', ' ');
        std::istringstream fields(line);
        for (std::string field; fields >> field;) {
            size_t used = 0;
            double v = 0;
            try {
                v = std::stod(field, &used);
            } catch (const std::exception &) {
                used = 0;
            }
            if (used != field.size()) {
                error = "line " + std::to_string(number) + ": not a number: " + field;
                return {};
            }
            if (!(std::fabs(v) <= 1)) {
                error = "line " + std::to_string(number) + ": samples must lie in -1..1";
                return {};
            }
            values.push_back(v);
        }
    }
    if (values.empty())
        error = "no samples";
    return values;
}

std::vector<double> arbitraryValues(const std::vector<double> &volts)
{
    std::vector<double> out;
    out.reserve(volts.size());
    for (double v : volts)
        out.push_back(std::clamp(v / MAX_VOLTS, -1.0, 1.0));
    return out;
}

std::string generatorError(const GeneratorSettings &s, const ArbitraryWave &arb)
{
    if (!(s.frequency > 0 && s.frequency <= dds::MAX_FREQUENCY))
        return "frequency must lie in 0..75 MHz";
    if (s.mode == GeneratorMode::Arbitrary)
        return arb.values.empty() ? "no arbitrary waveform loaded" : "";
    if (!(s.amplitude >= 0 && s.amplitude <= MAX_VOLTS))
        return "amplitude must lie in 0..3.5 V";
    if (!(std::fabs(s.offset) <= MAX_VOLTS))
        return "offset must lie in -3.5..3.5 V";
    if (s.burst && (s.cycles < 1 || s.cycles > MAX_CYCLES))
        return "burst cycles must lie in 1..65536";
    if (s.modulation == Modulation::AM && !(s.am_depth >= 0 && s.am_depth <= 1))
        return "AM depth must lie in 0..1";
    if (modulated(s) && !(s.mod_frequency > 0 && s.mod_frequency <= dds::MAX_FREQUENCY))
        return "modulation frequency must lie in 0..75 MHz";
    if (s.modulation == Modulation::FM && !(s.fm_deviation >= 0 && s.fm_deviation / s.mod_frequency < dds::MAX_FM_INDEX))
        return "FM deviation must be below 32 times the modulation frequency";
    if (s.sweep && (s.sweep_steps < 1 || !(s.sweep_start > 0) || !(s.sweep_stop > 0)
                    || s.sweep_start > dds::MAX_FREQUENCY || s.sweep_stop > dds::MAX_FREQUENCY || !(s.sweep_step_ms > 0)))
        return "sweep needs frequencies in 0..75 MHz, at least 1 step and a positive step time";
    try {
        dds::check_shape(s.shape);
    } catch (const std::invalid_argument &e) {
        return e.what();
    }
    return "";
}

uint8_t generatorFlags(const GeneratorSettings &s)
{
    if (s.mode == GeneratorMode::Arbitrary)
        return dds::ARBITRARY_MODE;
    uint8_t flags = dds::FLAG_DDS;
    if (s.burst)
        flags |= dds::FLAG_BURST;
    if (s.modulation == Modulation::AM)
        flags |= dds::FLAG_AM;
    if (s.modulation == Modulation::FM)
        flags |= dds::FLAG_FM;
    if (modulated(s) && s.mod_source >= 0)
        flags |= dds::FLAG_EXTERNAL;
    return flags;
}

uint8_t generatorSource(const GeneratorSettings &s)
{
    return static_cast<uint8_t>(modulated(s) && s.mod_source >= 0 ? s.mod_source : 0);
}

dds::Carrier generatorCarrier(const GeneratorSettings &s, float cal, double frequency)
{
    dds::Carrier c;
    c.frequency = frequency;
    c.amplitude_mv = static_cast<int>(std::nearbyint(s.amplitude * MV_PER_V));
    c.offset_mv = dds::offset_command_mv(s.offset * MV_PER_V, cal);
    c.cycles = s.burst ? s.cycles : 0;
    if (s.modulation == Modulation::AM)
        c.am_depth = s.am_depth;
    if (s.modulation == Modulation::FM)
        c.fm_index = s.fm_deviation / s.mod_frequency;
    return c;
}

dds::Packets applyPackets(const std::optional<GeneratorSettings> &applied, const GeneratorSettings &next,
                          const ArbitraryWave &arb, bool arbChanged, float cal, std::mt19937 &rng)
{
    if (!next.output)
        return applied && !applied->output ? dds::Packets{} : dds::Packets{dds::cmd_output(false)};
    const bool wasOn = applied && applied->output;
    if (next.mode == GeneratorMode::Arbitrary) {
        bool same = wasOn && applied->mode == GeneratorMode::Arbitrary && applied->frequency == next.frequency
                    && !arbChanged;
        return same ? dds::Packets{} : dds::arb_sequence(arb.values, next.frequency, cal);
    }
    const dds::Carrier carrier = generatorCarrier(next, cal, next.frequency);
    if (!wasOn || applied->mode != GeneratorMode::Shape || !sameWave(applied->shape, next.shape)
        || generatorFlags(*applied) != generatorFlags(next) || generatorSource(*applied) != generatorSource(next)) {
        std::optional<double> modFrequency;
        if (internalModulation(next))
            modFrequency = next.mod_frequency;
        return dds::start_sequence(generatorFlags(next), dds::shape_codes(next.shape, rng), carrier, cal, generatorSource(next),
                                   modFrequency);
    }
    dds::Packets out;
    if (internalModulation(next) && applied->mod_frequency != next.mod_frequency)
        out.push_back(dds::cmd_modulation_frequency(next.mod_frequency));
    dds::Packet cmd = dds::cmd_carrier(carrier, cal);
    if (cmd != dds::cmd_carrier(generatorCarrier(*applied, cal, applied->frequency), cal))
        out.push_back(cmd);
    return out;
}

} // namespace processing
