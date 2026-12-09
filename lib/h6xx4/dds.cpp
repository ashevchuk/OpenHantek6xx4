// SPDX-License-Identifier: GPL-3.0-or-later

#include "dds.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace h6xx4::dds {

namespace {

constexpr uint8_t CMD_OUTPUT = 0x30;
constexpr uint8_t CMD_DIVIDER = 0x31; // 6 bytes: arbitrary-mode clock divider; 8 bytes: modulation frequency
constexpr uint8_t CMD_SAMPLES = 0x32;
constexpr uint8_t CMD_LENGTH = 0x33;
constexpr uint8_t CMD_MODE = 0x34;
constexpr uint8_t CMD_CARRIER = 0x35;

constexpr double FREQUENCY_SCALE = 1408062.41402888; // frequency word per Hz: 2^48 / 199.902 MHz
constexpr int FREQUENCY_BYTES = 6;
constexpr int AMPLITUDE_FULL_SCALE = 2048;
// The DLL scales the amplitude and the AM fields with single-precision constants.
constexpr float INV_FULL_SCALE_F32 = 1.0f / 3500.0f;
constexpr float AM_SCALE = 2097152.0f;
constexpr float AM_DEPTH_SCALE = 1023.5f;
constexpr double FM_INDEX_SCALE = 2048.0;
constexpr int OFFSET_ZERO = 1 << 22;
constexpr int CARRIER_LEN = 28;
constexpr int CARRIER_MARKER = 26; // byte set to 1 in every carrier command
constexpr int CODE_SCALE = 2047;
constexpr size_t BLOCK_SAMPLES = 250;

constexpr double ARB_CLOCK = 200e6;
constexpr double ARB_SINGLE_PERIOD_LIMIT = 200e3; // above it the DLL packs several periods into the table
constexpr double ARB_DIVIDER_SCALE = ARB_CLOCK / ARB_MAX_POINTS;

constexpr int CAL_WORD = 1;
constexpr float CAL_DIVISOR = 1024.0f;
constexpr float CAL_LOW = 0.8f;
constexpr float CAL_HIGH = 1.2f;

constexpr double EXPONENT_RATE = 5.0;

void put_le(Packet &p, size_t at, uint64_t value, int bytes)
{
    for (int i = 0; i < bytes; i++)
        p[at + i] = static_cast<uint8_t>(value >> (8 * i));
}

void append_le(Packet &p, uint64_t value, int bytes)
{
    p.resize(p.size() + bytes);
    put_le(p, p.size() - bytes, value, bytes);
}

uint64_t frequency_word(double frequency)
{
    if (!(frequency >= 0))
        throw std::invalid_argument("negative frequency");
    return static_cast<uint64_t>(frequency * FREQUENCY_SCALE);
}

double shape_value(const Shape &s, double u, std::mt19937 &rng)
{
    switch (s.kind) {
    case ShapeKind::Sine:
        return std::sin(2 * M_PI * u);
    case ShapeKind::Square:
        return u < s.duty ? 1.0 : -1.0;
    case ShapeKind::Ramp:
        return u < s.duty ? 2 * u / s.duty - 1 : 1 - 2 * (u - s.duty) / (1 - s.duty);
    case ShapeKind::Trapezoid:
        if (u < s.rise)
            return 2 * u / s.rise - 1;
        if (u < s.rise + s.high)
            return 1.0;
        if (u < s.rise + s.high + s.fall)
            return 1 - 2 * (u - s.rise - s.high) / s.fall;
        return -1.0;
    case ShapeKind::Exponent: {
        double y = std::exp(-EXPONENT_RATE * u);
        return s.exponent_rise ? y : 1 - y;
    }
    case ShapeKind::Noise:
        return std::uniform_real_distribution<double>(-1.0, 1.0)(rng);
    case ShapeKind::Gauss: // HTHardDll FUN_10007b00 case 8: sine of a random angle times a random level
        return std::sin(std::uniform_real_distribution<double>(0, 2 * M_PI)(rng))
               * std::uniform_real_distribution<double>(0, 1)(rng);
    }
    return 0.0;
}

} // namespace

float calibration(const std::vector<uint16_t> &words)
{
    if (words.size() <= CAL_WORD)
        throw std::invalid_argument("DDS calibration block too short");
    float value = words[CAL_WORD] / CAL_DIVISOR;
    return value >= CAL_HIGH || value <= CAL_LOW ? 1.0f : value;
}

int offset_command_mv(double offset_mv, float cal)
{
    return static_cast<int>(std::nearbyint(offset_mv * cal)); // rounds half to even, as the Python tool
}

Packet cmd_output(bool on)
{
    return {CMD_OUTPUT, 0, static_cast<uint8_t>(on ? 0 : 1), 0};
}

Packet cmd_mode(uint8_t flags, uint8_t source)
{
    if ((flags & FLAG_AM) && (flags & FLAG_FM))
        throw std::invalid_argument("AM and FM exclude each other");
    return {CMD_MODE, 0, flags, source};
}

Packet cmd_carrier(const Carrier &c, float cal)
{
    int amplitude = std::min(c.amplitude_mv, FULL_SCALE_MV);
    int offset = std::clamp(c.offset_mv, -FULL_SCALE_MV, FULL_SCALE_MV);
    uint32_t am_word = 0;
    int64_t depth_word;
    if (!c.fm_index) {
        float depth = static_cast<float>(c.am_depth);
        am_word = static_cast<uint32_t>((2.0 - depth) * AM_SCALE);
        depth_word = static_cast<int64_t>(depth * static_cast<double>(AM_DEPTH_SCALE));
    } else {
        depth_word = static_cast<int64_t>(*c.fm_index * FM_INDEX_SCALE);
        if (depth_word < 0 || depth_word > 0xFFFF)
            throw std::invalid_argument("FM index out of range 0.." + std::to_string(MAX_FM_INDEX));
    }
    Packet p(CARRIER_LEN, 0);
    p[0] = CMD_CARRIER;
    put_le(p, 2, frequency_word(c.frequency), FREQUENCY_BYTES);
    put_le(p, 8, static_cast<uint32_t>(static_cast<int64_t>((1 - offset * (1.0 / FULL_SCALE_MV)) * OFFSET_ZERO)), 4);
    put_le(p, 12,
           static_cast<uint16_t>(static_cast<int64_t>(double(amplitude) * AMPLITUDE_FULL_SCALE * double(cal)
                                                      * double(INV_FULL_SCALE_F32))),
           2);
    put_le(p, 14, static_cast<uint16_t>(std::max(c.cycles - 1, 0)), 2);
    put_le(p, 16, am_word, 4);
    put_le(p, 20, static_cast<uint16_t>(depth_word), 2);
    p[CARRIER_MARKER] = 1;
    return p;
}

Packet cmd_modulation_frequency(double frequency)
{
    Packet p{CMD_DIVIDER, 0};
    append_le(p, frequency_word(frequency), FREQUENCY_BYTES);
    return p;
}

Packet cmd_arb_divider(uint32_t divider)
{
    Packet p{CMD_DIVIDER, 0};
    append_le(p, divider, 4);
    return p;
}

Packets cmd_waveform(const std::vector<uint16_t> &samples)
{
    if (samples.empty() || samples.size() > WAVE_POINTS)
        throw std::invalid_argument("waveform of " + std::to_string(samples.size()) + " samples, expected 1.."
                                    + std::to_string(WAVE_POINTS));
    Packets out;
    Packet length{CMD_LENGTH, 0};
    append_le(length, samples.size() - 1, 2);
    out.push_back(length);
    for (size_t start = 0; start < samples.size(); start += BLOCK_SAMPLES) {
        size_t n = std::min(BLOCK_SAMPLES, samples.size() - start);
        Packet block{CMD_SAMPLES, static_cast<uint8_t>(n)};
        for (size_t i = 0; i < n; i++)
            append_le(block, samples[start + i], 2);
        out.push_back(block);
    }
    return out;
}

int code(double y)
{
    return std::clamp(static_cast<int>(CODE_MID - CODE_SCALE * y), 0, CODE_MAX);
}

std::vector<uint16_t> dds_samples(const std::vector<int> &codes)
{
    std::vector<uint16_t> out;
    out.reserve(codes.size());
    for (int c : codes)
        out.push_back(static_cast<uint16_t>(c - CODE_MID));
    return out;
}

std::vector<uint16_t> arb_samples(const std::vector<int> &codes, float cal)
{
    std::vector<uint16_t> out;
    out.reserve(codes.size());
    for (int c : codes)
        out.push_back(static_cast<uint16_t>(std::max(static_cast<int>((c - CODE_MID) * double(cal)) + CODE_MID, 0)));
    return out;
}

ArbClock arb_clock(double frequency)
{
    if (!(frequency > 0))
        throw std::invalid_argument("frequency must be positive");
    double period = 1.0 / frequency;
    if (frequency <= ARB_SINGLE_PERIOD_LIMIT) {
        auto divider = static_cast<uint32_t>(period * ARB_DIVIDER_SCALE);
        if (divider)
            return {divider, std::min(static_cast<int>(ARB_CLOCK * period / divider), ARB_MAX_POINTS), 1};
    }
    double period_samples = ARB_CLOCK / frequency;
    int periods = 1;
    while ((periods + 1) * period_samples <= ARB_MAX_POINTS)
        periods++;
    return {0, std::min(static_cast<int>(periods * period_samples), ARB_MAX_POINTS), periods};
}

void check_shape(const Shape &s)
{
    if ((s.kind == ShapeKind::Square || s.kind == ShapeKind::Ramp) && !(s.duty > 0 && s.duty < 1))
        throw std::invalid_argument("duty out of range 0..1");
    if (s.kind == ShapeKind::Trapezoid
        && (std::min({s.rise, s.high, s.fall}) < 0 || std::min(s.rise, s.fall) == 0 || s.rise + s.high + s.fall > 1))
        throw std::invalid_argument("trapezoid: rise and fall must be positive and rise + high + fall at most 1");
}

std::vector<int> shape_codes(const Shape &s, std::mt19937 &rng, int points)
{
    check_shape(s);
    std::vector<int> out;
    out.reserve(points);
    for (int i = 0; i < points; i++) {
        double x = static_cast<double>(i) / points + s.phase;
        out.push_back(code(shape_value(s, x - std::floor(x), rng)));
    }
    return out;
}

std::vector<double> resample(const std::vector<double> &values, int points, int periods)
{
    if (values.empty())
        throw std::invalid_argument("empty waveform");
    const double n = static_cast<double>(values.size());
    std::vector<double> out;
    out.reserve(points);
    for (int i = 0; i < points; i++) {
        double x = std::fmod(static_cast<double>(i) * periods * n / points, n);
        auto k = static_cast<size_t>(x);
        double frac = x - static_cast<double>(k);
        out.push_back(values[k] * (1 - frac) + values[(k + 1) % values.size()] * frac);
    }
    return out;
}

std::vector<double> sweep_frequencies(double start, double stop, int steps, bool logarithmic)
{
    if (steps < 1)
        throw std::invalid_argument("a sweep needs at least 1 step");
    std::vector<double> out;
    if (logarithmic) {
        if (start <= 0 || stop <= 0)
            throw std::invalid_argument("a logarithmic sweep needs positive frequencies");
        double ratio = std::pow(stop / start, 1.0 / steps);
        for (int i = 0; i <= steps; i++)
            out.push_back(start * std::pow(ratio, i));
    } else {
        for (int i = 0; i <= steps; i++)
            out.push_back(start + (stop - start) * i / steps);
    }
    return out;
}

Packets start_sequence(uint8_t flags, const std::vector<int> &codes, const Carrier &carrier, float cal, uint8_t source,
                       std::optional<double> modulation_frequency)
{
    Packets out{cmd_mode(flags, source)};
    for (auto &p : cmd_waveform(dds_samples(codes)))
        out.push_back(std::move(p));
    if (modulation_frequency)
        out.push_back(cmd_modulation_frequency(*modulation_frequency));
    out.push_back(cmd_carrier(carrier, cal));
    out.push_back(cmd_output(true));
    return out;
}

Packets arb_sequence(const std::vector<double> &values, double frequency, float cal)
{
    ArbClock clock = arb_clock(frequency);
    std::vector<int> codes;
    for (double v : resample(values, clock.points, clock.periods))
        codes.push_back(code(v));
    Packets out{cmd_mode(ARBITRARY_MODE), cmd_output(false), cmd_arb_divider(clock.divider), cmd_output(true)};
    for (auto &p : cmd_waveform(arb_samples(codes, cal)))
        out.push_back(std::move(p));
    return out;
}

Packets trigger_sequence(uint8_t flags, uint8_t source)
{
    return {cmd_mode(flags | FLAG_TRIGGER, source), cmd_mode(flags, source)};
}

const char *shape_name(ShapeKind k)
{
    switch (k) {
    case ShapeKind::Sine: return "sine";
    case ShapeKind::Square: return "square";
    case ShapeKind::Ramp: return "ramp";
    case ShapeKind::Trapezoid: return "trapezoid";
    case ShapeKind::Exponent: return "exponent";
    case ShapeKind::Noise: return "noise";
    case ShapeKind::Gauss: return "gauss";
    }
    return "";
}

std::optional<ShapeKind> shape_from_name(const std::string &name)
{
    for (auto k : {ShapeKind::Sine, ShapeKind::Square, ShapeKind::Ramp, ShapeKind::Trapezoid, ShapeKind::Exponent,
                   ShapeKind::Noise, ShapeKind::Gauss})
        if (name == shape_name(k))
            return k;
    return {};
}

} // namespace h6xx4::dds
