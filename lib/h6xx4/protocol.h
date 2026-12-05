// SPDX-License-Identifier: GPL-3.0-or-later
//
// Command encoding of the Hantek 6254BD, ported from the libsigrok driver
// hantek-6xx4 (src/hardware/hantek-6xx4/protocol.c, the part without USB
// I/O). Names and order follow the C source so the two can be compared side
// by side; tests/reference holds the C original for differential tests.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace h6xx4 {

constexpr int CHANNELS = 4;
constexpr int NUM_TIMEBASES = 36;      // 2 ns/div .. 1000 s/div
constexpr int FIRST_ROLL_TIMEBASE = 25; // 500 ms/div; slower timebases stream (roll mode)
constexpr int ROLL_MAX_SAMPLES = 4096;  // per channel and read, as the SDK reads
constexpr int ROLL_INTERVAL_US = 100000; // the SDK reads roll data every 100 ms
constexpr int NUM_VDIVS = 12;           // 2 mV/div .. 10 V/div
constexpr int CAL_OFFSET_LEN = 577;
constexpr int CAL_GAIN_LEN = 289;
constexpr int MAX_CMD_LEN = 26;
constexpr int DEPTH_STEP = 512;         // record lengths are whole USB packets
constexpr double SAMPLE_CLOCK = 125000000.0;
// Screen codes per vertical division, centred on code 128; the device's
// 256 codes span about 8.26 divisions.
constexpr float CODES_PER_DIV = 31.0f; // the SDK divides by 31, not 32
constexpr int SCREEN_CENTER_CODE = 128;

enum Coupling : uint8_t {
    DC,
    AC,
    GND,
};

// Acquisition settings, in the units and index spaces of the vendor SDK.
// Pulse-width trigger conditions, as codes of the device (from hardware
// tests with a GPS PPS pulse); "equal" is within +-5 %.
enum PulseCondition : uint8_t { PULSE_EQUAL, PULSE_NOT_EQUAL, PULSE_LONGER, PULSE_SHORTER };
constexpr uint64_t PULSE_TICK_NS = 8;
// The upper bound (width + 5 %) in ticks must fit 32 bits.
constexpr uint64_t PULSE_MAX_NS = 0xFFFFFFFFull * PULSE_TICK_NS / 105 * 100;

struct Settings {
    uint8_t mask = 0;                         // enabled channels, bit 0 = CH1
    std::array<uint8_t, CHANNELS> vdiv{};     // index into the V/div table
    std::array<uint8_t, CHANNELS> coupling{};
    std::array<uint8_t, CHANNELS> level{};    // screen code (0..255) of 0 V
    uint8_t timebase = 0;                     // index into the timebase table
    bool auto_sweep = false;
    uint8_t slope = 0;                        // 0 rising, 1 falling
    uint8_t trigger_source = 0;               // channel index
    uint8_t trigger_level = 0;                // screen code
    uint8_t trigger_position = 0;             // percent of the record before the trigger
    uint32_t depth = 0;                       // samples per channel
    bool roll = false;
    bool peak_detect = false;
    std::array<bool, CHANNELS> bandwidth_limit{};
    uint32_t divider = 0;                     // sample clock divider; 0 takes it from the timebase
    // Pulse-width trigger instead of the edge trigger when the width is set.
    // The trigger point is the end of the qualifying pulse.
    uint64_t pulse_width_ns = 0;
    uint8_t pulse_condition = PULSE_EQUAL;
    bool pulse_positive = true;
};

// Read position of a roll-mode acquisition.
struct RollState {
    uint32_t last = 0;     // buffer address up to which data has been read
    bool started = false;  // the first read only latches the write position
};

struct Calibration {
    std::array<uint16_t, CAL_OFFSET_LEN> offsets{};
    std::array<uint16_t, CAL_GAIN_LEN> gains{};
};

// One bulk command and the pause the vendor software keeps before it.
struct Command {
    uint8_t len = 0;
    std::array<uint8_t, MAX_CMD_LEN> data{};
    uint8_t pause_ms = 0;
};

// {numerator, denominator}
extern const std::array<std::array<uint64_t, 2>, NUM_VDIVS> vdivs;
extern const std::array<std::array<uint64_t, 2>, NUM_TIMEBASES> timebases;

int sampling_mode(uint8_t mask, unsigned int timebase);
unsigned int effective_timebase(const Settings &s);
double capture_rate(const Settings &s);
uint32_t divider_for_rate(double rate);
double sample_rate(unsigned int timebase, int mode);
unsigned int pcb_number(const uint8_t *field, size_t len);
void sanitize_offsets(uint16_t *cal);
void sanitize_gains(uint16_t *cal);
std::vector<Command> build_configure(const Settings &s, const Calibration &cal,
                                     uint16_t fpga_version, unsigned int pcb_number);
uint32_t start_address(const Settings &s, int64_t pointer, uint16_t fpga_version);
int64_t parse_pointer(const uint8_t *reply);
int channels_read(uint8_t mask);
uint32_t max_depth(uint8_t mask);
bool roll_step(RollState &state, int64_t pointer, uint8_t mask, uint32_t &address,
               uint32_t &count);
uint8_t code_from_raw(uint8_t raw);
float volts_per_code(unsigned int vdiv, float probe);

} // namespace h6xx4
