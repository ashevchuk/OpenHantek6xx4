// SPDX-License-Identifier: GPL-3.0-or-later
//
// Settings of the signal generator in user terms (volts, hertz) and the
// commands that move the device from one setting to the next. As the
// vendor software, a change of frequency, amplitude or offset sends only the
// carrier command; a change of shape or mode sends the whole sequence.

#pragma once

#include <h6xx4/dds.h>

#include <optional>
#include <random>
#include <string>
#include <vector>

namespace processing {

enum class GeneratorMode { Shape, Arbitrary };
enum class Modulation { None, AM, FM };
constexpr int INTERNAL_MODULATION = -1; // mod_source: the internal oscillator, else a scope channel

struct GeneratorSettings {
    bool output = false;
    GeneratorMode mode = GeneratorMode::Shape;
    h6xx4::dds::Shape shape;
    double frequency = 1000;  // Hz; also the arbitrary waveform's repetition rate
    double amplitude = 1.0;   // V peak
    double offset = 0.0;      // V
    bool burst = false;
    int cycles = 1;
    Modulation modulation = Modulation::None;
    double am_depth = 0.5;
    double fm_deviation = 1000; // Hz
    double mod_frequency = 100; // Hz
    int mod_source = INTERNAL_MODULATION;
    bool sweep = false;
    double sweep_start = 20;
    double sweep_stop = 100e3;
    int sweep_steps = 50;
    double sweep_step_ms = 200;
    bool sweep_log = false;
};

// One period of an arbitrary waveform, -1..1 of full scale.
struct ArbitraryWave {
    std::vector<double> values;
    std::string description;
};

// One period from text, as hantek6254.py dds arb reads it: numbers in -1..1
// separated by spaces, commas or newlines, "#" starts a comment. On a
// malformed text the result is empty and error says why.
std::vector<double> parseWaveform(const std::string &text, std::string &error);

// Volts of one period to arbitrary-waveform values (clipped to full scale).
std::vector<double> arbitraryValues(const std::vector<double> &volts);

// Why the settings cannot be sent, or empty.
std::string generatorError(const GeneratorSettings &s, const ArbitraryWave &arb);

uint8_t generatorFlags(const GeneratorSettings &s);
// The modulation source channel byte of the mode command.
uint8_t generatorSource(const GeneratorSettings &s);
// The carrier command's fields; frequency replaces s.frequency (sweep steps).
h6xx4::dds::Carrier generatorCarrier(const GeneratorSettings &s, float cal, double frequency);

// Commands from the applied settings (none: unknown device state) to next.
// next must be free of generatorError().
h6xx4::dds::Packets applyPackets(const std::optional<GeneratorSettings> &applied, const GeneratorSettings &next,
                                 const ArbitraryWave &arb, bool arbChanged, float cal, std::mt19937 &rng);

} // namespace processing
