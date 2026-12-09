// SPDX-License-Identifier: GPL-3.0-or-later
//
// Signal generator (DDS) commands of the Hantek 6254BD, ported from
// hantek6254-linux (hantek6254/dds.py). The encodings follow HTHardDll.dll
// and the USB traffic of the vendor's Scope.exe; the two deliberate
// departures from the vendor, found on hardware, are offset_command_mv() and
// TRIGGER_HOLD. Only FPGA versions from MIN_FPGA are covered.

#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace h6xx4::dds {

using Packet = std::vector<uint8_t>;
using Packets = std::vector<Packet>;

constexpr unsigned int MIN_FPGA = 0xC000;

constexpr uint8_t FLAG_DDS = 0x01;
constexpr uint8_t FLAG_EXTERNAL = 0x02; // modulation from a scope input instead of the internal oscillator
constexpr uint8_t FLAG_BURST = 0x04;
constexpr uint8_t FLAG_AM = 0x08;
constexpr uint8_t FLAG_FM = 0x10;
constexpr uint8_t FLAG_TRIGGER = 0x40;
constexpr uint8_t ARBITRARY_MODE = 0x00;

constexpr int FULL_SCALE_MV = 3500;
constexpr double MAX_FREQUENCY = 75e6; // the vendor software's limit
constexpr double DEFAULT_AM_DEPTH = 0.5; // Scope.exe sends it also when nothing is modulated
constexpr double MAX_FM_INDEX = 0xFFFF / 2048.0;
constexpr int WAVE_POINTS = 4096;
constexpr int CODE_MID = 2048;
constexpr int CODE_MAX = 4095;
constexpr int ARB_MAX_POINTS = 2048;

constexpr uint16_t CAL_ADDR = 0x15E0;
constexpr int CAL_WORDS = 4;

// Cleared at once (about 1 ms later) the trigger flag starts no burst; 1 ms
// works on the tested unit, Scope.exe holds it about 12 ms.
constexpr std::chrono::milliseconds TRIGGER_HOLD{10};

struct Carrier {
    double frequency = 1000.0; // Hz
    int amplitude_mv = 1000;   // peak, at most 3500
    int offset_mv = 0;         // -3500..3500, as sent (see offset_command_mv)
    int cycles = 0;            // burst length; 0 or 1 is one cycle
    double am_depth = DEFAULT_AM_DEPTH;
    std::optional<double> fm_index; // FM deviation / modulation frequency; empty selects the AM fields
};

enum class ShapeKind { Sine, Square, Ramp, Trapezoid, Exponent, Noise, Gauss };

struct Shape {
    ShapeKind kind = ShapeKind::Sine;
    double phase = 0.0; // fraction of a period
    double duty = 0.5;  // square and ramp
    double rise = 0.2;  // trapezoid, fractions of a period
    double high = 0.4;
    double fall = 0.2;
    bool exponent_rise = true;
};

struct ArbClock {
    uint32_t divider;
    int points;
    int periods;
};

// Amplitude correction from the 8 bytes at EEPROM CAL_ADDR (dsoGetDDSCali).
float calibration(const std::vector<uint16_t> &words);

// Offset to put in Carrier for a wanted output offset. cal is the gain of the
// whole output stage (measured: 1 V offset gave 1.10 V with cal 0.919), but
// the DLL applies it only to the amplitude.
int offset_command_mv(double offset_mv, float cal);

Packet cmd_output(bool on);
Packet cmd_mode(uint8_t flags, uint8_t source = 0);
Packet cmd_carrier(const Carrier &c, float cal);
Packet cmd_modulation_frequency(double frequency);
Packet cmd_arb_divider(uint32_t divider);
Packets cmd_waveform(const std::vector<uint16_t> &samples);

int code(double y);
std::vector<uint16_t> dds_samples(const std::vector<int> &codes);
std::vector<uint16_t> arb_samples(const std::vector<int> &codes, float cal);
ArbClock arb_clock(double frequency);

// Throws std::invalid_argument for duty/trapezoid values out of range.
void check_shape(const Shape &s);
std::vector<int> shape_codes(const Shape &s, std::mt19937 &rng, int points = WAVE_POINTS);
std::vector<double> resample(const std::vector<double> &values, int points, int periods);
std::vector<double> sweep_frequencies(double start, double stop, int steps, bool logarithmic);

// Mode, waveform, modulation frequency, carrier, output on: the order Scope.exe uses.
Packets start_sequence(uint8_t flags, const std::vector<int> &codes, const Carrier &carrier, float cal,
                       uint8_t source = 0, std::optional<double> modulation_frequency = {});
// values: one period, -1..1 of full scale (+-3.5 V).
Packets arb_sequence(const std::vector<double> &values, double frequency, float cal);
// Set and clear the trigger flag; keep TRIGGER_HOLD between the two.
Packets trigger_sequence(uint8_t flags, uint8_t source = 0);

const char *shape_name(ShapeKind k);
std::optional<ShapeKind> shape_from_name(const std::string &name);

} // namespace h6xx4::dds
