// SPDX-License-Identifier: GPL-3.0-or-later
//
// The command encoding follows Hantek's Android SDK (ht6000api) byte for
// byte. Several steps there use Java float and short arithmetic; they are
// kept as float and int16_t here, because the device receives the rounded
// results.

#include "protocol.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <limits>

namespace h6xx4 {

namespace {

constexpr unsigned int TIMEBASE_500NS = 7;
constexpr uint16_t FPGA_NEW_PROTOCOL = 0xB002;
constexpr uint16_t CAL_OFFSET_VALID = 0xFBCF;
constexpr uint16_t CAL_GAIN_VALID = 0xFACF;
constexpr int CAL_GAIN_UNITY = 1024;
constexpr int CAL_GAIN_MAX_DEVIATION = 180;
constexpr int ADC_CENTER = 128;
constexpr int ADC_RAW_LOW = 28;
constexpr int ADC_RAW_SPAN = 200;
constexpr int ADDRESS_WRAP = 65536;
constexpr int CAL_OFFSET_CH_STRIDE = 144; // offset words per channel
constexpr int CAL_OFFSET_ROW_LEN = 12;    // offset words per V/div row
constexpr int CAL_GAIN_CH_STRIDE = 72;    // gain words per channel
constexpr int CAL_GAIN_ROW_LEN = 6;       // gain words per V/div class
constexpr uint8_t PAUSE_ADC_SETUP_MS = 3;
constexpr uint8_t PAUSE_FRONTEND_MS = 4;
constexpr uint8_t PAUSE_FRONTEND_SETTLE_MS = 50;
constexpr int ADC_SETUP_CMDS = 5;

// HMCAD1511 ADC registers and field values, named as in its datasheet.
constexpr uint8_t HMCAD_REG_POWER = 0x0f;
constexpr uint8_t HMCAD_REG_CGAIN4 = 0x2a;
constexpr uint8_t HMCAD_REG_CGAIN2_1 = 0x2b;
constexpr uint8_t HMCAD_REG_CHANNEL_NUM = 0x31;
constexpr uint8_t HMCAD_REG_INP_SEL_ADC12 = 0x3a;
constexpr uint8_t HMCAD_REG_INP_SEL_ADC34 = 0x3b;
constexpr uint16_t HMCAD_POWER_ON = 0x0000;
constexpr uint16_t HMCAD_INP_SEL_IP1 = 0x02;
constexpr int HMCAD_CLK_DIVIDE_1 = 0;
constexpr int HMCAD_CLK_DIVIDE_2 = 1;
constexpr int HMCAD_CLK_DIVIDE_4 = 2;

constexpr unsigned int DIVIDED_TIMEBASE = 9; // 2 us/div: the fastest timebase that only divides the clock
constexpr int TICKS_PER_CLOCK = 8;           // the window command counts 1 ns ticks
constexpr int64_t ROLL_WRAP = 65535;         // both vendor drivers wrap the roll position at 0xffff

constexpr std::array<float, NUM_VDIVS> vdiv_volts = {
    0.002f, 0.005f, 0.01f, 0.02f, 0.05f, 0.1f,
    0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f,
};

constexpr std::array<uint8_t, NUM_VDIVS> gain_codes = {
    13, 10, 7, 5, 2, 0, 5, 2, 0, 5, 2, 0,
};

constexpr uint32_t dividers[] = {
    2, 5, 10, 25, 50, 100, 250, 500, 1000, 2500, 5000, 10000, 25000,
    50000, 100000, 250000, 500000, 1000000, 2500000, 5000000,
    10000000, 25000000, 50000000, 100000000, 250000000, 500000000,
    500000000,
};

int16_t wrap_int16(int64_t v)
{
    return static_cast<int16_t>(static_cast<uint16_t>(v & 0xffff));
}

void put_le(uint8_t *p, uint64_t v, int len)
{
    for (int i = 0; i < len; i++)
        p[i] = (v >> (8 * i)) & 0xff;
}

void put_le16(uint8_t *p, uint16_t v) { put_le(p, v, 2); }
void put_le32(uint8_t *p, uint32_t v) { put_le(p, v, 4); }

uint32_t get_le32(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24;
}

int popcount4(uint8_t mask)
{
    int n = 0;
    for (int i = 0; i < CHANNELS; i++)
        if (mask & (1 << i))
            n++;
    return n;
}

int first_channel(uint8_t mask)
{
    for (int i = 0; i < CHANNELS; i++)
        if (mask & (1 << i))
            return i;
    return -1;
}

int last_channel(uint8_t mask)
{
    for (int i = CHANNELS - 1; i >= 0; i--)
        if (mask & (1 << i))
            return i;
    return -1;
}

Command &add_cmd(std::vector<Command> &cmds, uint8_t pause_ms)
{
    Command &c = cmds.emplace_back();
    c.pause_ms = pause_ms;
    return c;
}

// Bytes are truncated to 8 bits, as the C compound literals of the driver do.
void cmd_bytes(Command &c, std::initializer_list<int> bytes)
{
    int i = 0;
    for (int b : bytes)
        c.data[i++] = static_cast<uint8_t>(b);
    c.len = static_cast<uint8_t>(i);
}

int adc_trim(double factor)
{
    double v = (1.0 - factor) / 0.003 + 32.0 + 0.5;
    if (v < 0.0)
        v = 0.0;
    if (v > 63.0)
        v = 63.0;
    return static_cast<int>(v);
}

// The FPGA divides by 2.5 for register value 1 (D = 2), else by D.
double effective_divider(uint32_t divider)
{
    return divider == 2 ? 2.5 : divider;
}

double timebase_scale(unsigned int timebase, int mode)
{
    static const double steps[] = {2.0, 4.0, 8.0};

    if (timebase <= TIMEBASE_500NS)
        return mode;
    if (timebase == 8)
        return 4.0;
    if (timebase == 9)
        return 8.0;
    if (timebase >= 10 && timebase <= 35) {
        unsigned int step = timebase - 10;
        return steps[step % 3] * std::pow(10.0, step / 3 + 1);
    }
    return 1.0;
}

int fpga_delay(uint16_t fpga_version)
{
    return (fpga_version == 0xA00A || fpga_version == 0xA00B) ? 246 : 230;
}

void cmd_window(Command &c, const Settings &s, uint16_t fpga_version, int mode)
{
    double scale = s.divider ? TICKS_PER_CLOCK * effective_divider(s.divider)
                             : timebase_scale(s.timebase, mode);
    int64_t depth = std::min<uint32_t>(s.depth, 65536);
    float pre_f = static_cast<float>(s.trigger_position * depth);
    pre_f = pre_f / 100.0f;
    int64_t pre = static_cast<int>(pre_f);
    int64_t post = depth - pre + 8;
    int64_t start = static_cast<int64_t>(((pre + 100) * scale + fpga_delay(fpga_version)) / 8.0);
    int64_t length = static_cast<int64_t>(post * scale / 8.0);
    c.data[0] = 0x10;
    put_le(&c.data[2], start, 6);
    put_le(&c.data[8], length, 6);
    c.len = 14;
}

// The board wires CH1..CH4 to the ADC inputs IP4..IP1.
uint16_t adc_input(int ch)
{
    return HMCAD_INP_SEL_IP1 << (CHANNELS - 1 - ch);
}

// The same input for both ADC cores of a pair (low and high byte).
uint16_t adc_pair_input(int ch)
{
    return adc_input(ch) * 0x0101;
}

void add_adc_write(std::vector<Command> &cmds, uint8_t pause_ms, uint8_t reg, uint16_t value)
{
    cmd_bytes(add_cmd(cmds, pause_ms), {0x08, 0, 0, value & 0xff, value >> 8, reg, 0x04, 0});
}

void add_adc_setup(std::vector<Command> &cmds, const Settings &s)
{
    // Dual mode with one enabled channel: the core pairs ADC1/2 and
    // ADC3/4 sample these channels, the enabled one and a neighbour.
    static const int single_channel_pairs[CHANNELS][2] = {
        {0, 1}, {2, 1}, {2, 3}, {0, 3},
    };
    uint8_t gain[CHANNELS];
    uint16_t inp_sel_12, inp_sel_34, gain_value;
    uint8_t gain_reg;
    int clk_divide, pair_a, pair_b, gain_b;

    int mode = sampling_mode(s.mask, effective_timebase(s));
    if (!mode)
        return;
    for (int i = 0; i < CHANNELS; i++)
        gain[i] = s.vdiv[i] < NUM_VDIVS ? gain_codes[s.vdiv[i]] : 0;
    int ch = first_channel(s.mask);

    if (mode == 4) {
        inp_sel_12 = adc_input(0) | adc_input(1) << 8;
        inp_sel_34 = adc_input(2) | adc_input(3) << 8;
        clk_divide = HMCAD_CLK_DIVIDE_4;
        gain_reg = HMCAD_REG_CGAIN4;
        gain_value = gain[0] | gain[1] << 4 | gain[2] << 8 | gain[3] << 12;
    } else {
        gain_b = gain[ch];
        if (mode == 1) {
            pair_a = ch;
            pair_b = ch;
        } else if (popcount4(s.mask) == 1) {
            pair_a = single_channel_pairs[ch][0];
            pair_b = single_channel_pairs[ch][1];
        } else {
            pair_a = ch;
            pair_b = last_channel(s.mask);
            gain_b = gain[pair_b];
        }
        inp_sel_12 = adc_pair_input(pair_a);
        inp_sel_34 = adc_pair_input(pair_b);
        clk_divide = mode == 2 ? HMCAD_CLK_DIVIDE_2 : HMCAD_CLK_DIVIDE_1;
        gain_reg = HMCAD_REG_CGAIN2_1;
        // Fields cgain2_ch1, cgain2_ch2, cgain1_ch1.
        gain_value = gain[ch] | gain_b << 4 | gain[ch] << 8;
    }

    add_adc_write(cmds, 0, HMCAD_REG_INP_SEL_ADC12, inp_sel_12);
    add_adc_write(cmds, PAUSE_ADC_SETUP_MS, HMCAD_REG_INP_SEL_ADC34, inp_sel_34);
    add_adc_write(cmds, PAUSE_ADC_SETUP_MS, HMCAD_REG_POWER, HMCAD_POWER_ON);
    add_adc_write(cmds, PAUSE_ADC_SETUP_MS, HMCAD_REG_CHANNEL_NUM,
                  static_cast<uint16_t>(mode | clk_divide << 8));
    add_adc_write(cmds, PAUSE_ADC_SETUP_MS, gain_reg, gain_value);
}

void cmd_channel_select(Command &c, const Settings &s, int mode)
{
    int last_full_rate_tb, max_halvings, source_slot;

    uint8_t mask = s.mask;
    unsigned int tb = effective_timebase(s);
    uint8_t src = s.trigger_source;
    int count = popcount4(mask);
    // How often the sample rate is halved below the maximum for the
    // channel count, capped per count. Its meaning inside the FPGA is
    // not known.
    if (count == 1) {
        last_full_rate_tb = TIMEBASE_500NS - 1;
        max_halvings = 3;
    } else if (count == 2) {
        last_full_rate_tb = TIMEBASE_500NS;
        max_halvings = 2;
    } else if (count >= 3) {
        last_full_rate_tb = TIMEBASE_500NS + 1;
        max_halvings = 1;
    } else {
        last_full_rate_tb = 0;
        max_halvings = 0;
    }
    int rate_halvings = std::clamp(static_cast<int>(tb) - last_full_rate_tb, 0, max_halvings);
    int source_disabled = (mask >> src) & 1 ? 0 : 1;
    if (mode == 1)
        source_slot = 0;
    else if (mode == 2 && count == 1)
        source_slot = (mask == 1 || mask == 4) ? 0 : 1;
    else if (mode == 2)
        source_slot = (mask >> src) == 1 ? 1 : 0;
    else if (mode == 4)
        source_slot = src;
    else
        source_slot = 0;
    uint8_t byte2 = 63 & (((mask & 15) << 2) | (rate_halvings & 3));
    // Bit 6 enables peak detect, as Hantek's Windows driver sets it; the
    // Android SDK masks this byte to 6 bits.
    if (s.peak_detect)
        byte2 |= 0x40;
    cmd_bytes(c, {0x12, 0, byte2, 0, (max_halvings - rate_halvings) & 3,
                  ((source_disabled << 2) | source_slot) & 0xff});
}

void cmd_channel_offset(Command &c, const uint16_t *cal, const Settings &s, int ch, int mode)
{
    // V/div index -> calibrated V/div row and divisor; -1: calibrated itself.
    static const int rows[NUM_VDIVS] = {5, 5, 5, 5, 5, -1, 8, 8, -1, 11, 11, -1};
    static const float divisors[NUM_VDIVS] = {
        50.0f, 20.0f, 10.0f, 5.0f, 2.0f, 0, 5.0f, 2.0f, 0, 5.0f, 2.0f, 0,
    };
    unsigned int low, high, mid, half;
    float t;

    unsigned int column = mode == 4 ? 4 : mode == 2 ? 2 : 0;
    unsigned int vdiv = s.vdiv[ch];
    unsigned int level = s.level[ch];
    int row = rows[vdiv];
    int base = ch * CAL_OFFSET_CH_STRIDE + column;
    if (row >= 0) {
        low = cal[base + row * CAL_OFFSET_ROW_LEN];
        high = cal[base + row * CAL_OFFSET_ROW_LEN + 1];
        t = static_cast<float>(static_cast<int>(low + high));
        t = t / 2.0f;
        t = t + 0.5f;
        mid = static_cast<uint16_t>(static_cast<int>(t));
        if (vdiv == 3) {
            half = static_cast<uint16_t>(
                static_cast<int>((static_cast<int>(high) - static_cast<int>(mid)) / 5.0 + 0.5));
        } else {
            t = static_cast<float>(static_cast<int>(high) - static_cast<int>(mid));
            t = t / divisors[vdiv];
            t = t + 0.5f;
            half = static_cast<uint16_t>(static_cast<int>(t));
        }
        high = static_cast<uint16_t>(mid + half);
        low = static_cast<uint16_t>(mid - half);
    } else {
        low = cal[base + vdiv * CAL_OFFSET_ROW_LEN];
        high = cal[base + vdiv * CAL_OFFSET_ROW_LEN + 1];
    }
    float span = static_cast<float>(static_cast<int>(high) - static_cast<int>(low));
    float value = span / 255.0f;
    value = value * static_cast<float>(level);
    value = value + static_cast<float>(low);
    int16_t dac = wrap_int16(static_cast<int>(value));
    cmd_bytes(c, {ch == 0 ? 0 : 1 << (ch - 1), 0, static_cast<uint16_t>(dac) & 0xff,
                  (static_cast<uint16_t>(dac) >> 8) & 0xff});
}

int vdiv_class(unsigned int vdiv)
{
    if (vdiv <= 5)
        return 5;
    if (vdiv <= 8)
        return 7;
    return 9;
}

int16_t gain_cal(const uint16_t *gains, const Settings &s, int ch, int k)
{
    return wrap_int16(gains[ch * CAL_GAIN_CH_STRIDE + vdiv_class(s.vdiv[ch]) * CAL_GAIN_ROW_LEN + k]);
}

void cmd_gain_calibration(Command &c, const uint16_t *gains, const Settings &s, int mode)
{
    int16_t cal[4];
    int levels[4];

    if (mode == 1) {
        int ch = first_channel(s.mask);
        for (int k = 0; k < 4; k++) {
            cal[k] = gain_cal(gains, s, ch, 0);
            levels[k] = s.level[ch];
        }
    } else if (mode == 2) {
        int first = first_channel(s.mask);
        int second = last_channel(s.mask);
        for (int k = 0; k < 4; k++) {
            cal[k] = gain_cal(gains, s, first, 1);
            levels[k] = s.level[first];
        }
        if (second != first) {
            levels[2] = s.level[second];
            levels[3] = s.level[second];
        }
    } else {
        for (int k = 0; k < 4; k++) {
            cal[k] = gain_cal(gains, s, k, 2);
            levels[k] = s.level[k];
        }
    }
    c.data[0] = 0x1e;
    for (int k = 0; k < 4; k++) {
        levels[k] = wrap_int16(static_cast<int>(((levels[k] & 0xffff) - ADC_CENTER) * 200.0 / 256.0 + 128.5));
        put_le16(&c.data[2 + 2 * k], static_cast<uint16_t>(cal[k]));
    }
    for (int k = 0; k < 4; k++) {
        if (cal[k] == CAL_GAIN_UNITY)
            continue;
        int64_t value = static_cast<int>((1.0 - static_cast<uint16_t>(cal[k]) / 1024.0)
                                         * (levels[k] & 0xffff) * 1024.0 + 0.5);
        if (value < 0)
            value += 33554432;
        put_le32(&c.data[10 + 4 * k], static_cast<uint32_t>(value));
    }
    c.len = 26;
}

void cmd_trigger_level(Command &c, uint8_t level)
{
    float t = static_cast<float>(level * 200);
    t = t / 256.0f;
    t = t + 28.5f;
    int center = wrap_int16(static_cast<int>(t));
    int upper = wrap_int16(center + 4);
    int lower = wrap_int16(center - 4);
    upper = std::clamp(upper, 0, 228);
    lower = std::max(lower, 0);
    if (lower > 228)
        lower = 552; // the SDK's clamp writes 552; kept for byte equality
    c.data[0] = 0x07;
    c.data[1] = 0;
    for (int k = 0; k < 4; k++) {
        c.data[2 + 4 * k] = upper & 0xff;
        c.data[3 + 4 * k] = upper & 0xff;
        c.data[4 + 4 * k] = lower & 0xff;
        c.data[5 + 4 * k] = lower & 0xff;
    }
    for (int k = 0; k < 8; k++)
        c.data[18 + k] = center & 0xff;
    c.len = 26;
}

} // namespace

const std::array<std::array<uint64_t, 2>, NUM_VDIVS> vdivs = {{
    {2, 1000}, {5, 1000}, {10, 1000}, {20, 1000},
    {50, 1000}, {100, 1000}, {200, 1000}, {500, 1000},
    {1, 1}, {2, 1}, {5, 1}, {10, 1},
}};

const std::array<std::array<uint64_t, 2>, NUM_TIMEBASES> timebases = {{
    {2, 1000000000}, {5, 1000000000}, {10, 1000000000},
    {20, 1000000000}, {50, 1000000000}, {100, 1000000000},
    {200, 1000000000}, {500, 1000000000}, {1, 1000000},
    {2, 1000000}, {5, 1000000}, {10, 1000000}, {20, 1000000},
    {50, 1000000}, {100, 1000000}, {200, 1000000}, {500, 1000000},
    {1, 1000}, {2, 1000}, {5, 1000}, {10, 1000}, {20, 1000},
    {50, 1000}, {100, 1000}, {200, 1000}, {500, 1000},
    {1, 1}, {2, 1}, {5, 1}, {10, 1}, {20, 1}, {50, 1},
    {100, 1}, {200, 1}, {500, 1}, {1000, 1},
}};

int sampling_mode(uint8_t mask, unsigned int timebase)
{
    int count = popcount4(mask);
    if (count >= 3)
        return 4;
    if (count == 2)
        return timebase <= TIMEBASE_500NS ? 2 : 4;
    if (count == 1) {
        if (timebase < TIMEBASE_500NS)
            return 1;
        return timebase == TIMEBASE_500NS ? 2 : 4;
    }
    return 0;
}

double sample_rate(unsigned int timebase, int mode)
{
    if (timebase <= TIMEBASE_500NS) {
        if (timebase == TIMEBASE_500NS)
            return mode == 4 ? 2.5e8 : 5.0e8;
        if (mode == 4)
            return 2.5e8;
        return mode == 2 ? 5.0e8 : 1.0e9;
    }
    unsigned int step = timebase + 1;
    double mantissa = (step % 3 == 0) ? 1 : (step % 3 == 1) ? 2 : 5;
    return 2.5e11 / (mantissa * std::pow(10.0, step / 3));
}

unsigned int pcb_number(const uint8_t *field, size_t len)
{
    unsigned int number = 0, power = 1;
    for (int i = static_cast<int>(len) - 1; i >= 0; i--) {
        int digit = field[i] - '0';
        if (digit >= 0 && digit <= 9) {
            number += digit * power;
            power *= 10;
        }
    }
    return number;
}

void sanitize_offsets(uint16_t *cal)
{
    static const uint16_t defaults[] = {
        16602, static_cast<uint16_t>(-5425), 17528, static_cast<uint16_t>(-6335),
        17710, static_cast<uint16_t>(-6636),
    };
    constexpr int num_defaults = sizeof(defaults) / sizeof(defaults[0]);

    if (cal[CAL_OFFSET_LEN - 1] == CAL_OFFSET_VALID)
        return;
    for (int i = 0; i < CAL_OFFSET_LEN - 1; i++) {
        int row = (i % CAL_OFFSET_CH_STRIDE) / CAL_OFFSET_ROW_LEN;
        int col = (i % CAL_OFFSET_CH_STRIDE) % CAL_OFFSET_ROW_LEN;
        if (row == 5 || row == 8 || row == 11)
            cal[i] = col < num_defaults ? defaults[col] : 0;
    }
}

void sanitize_gains(uint16_t *cal)
{
    for (int i = 0; i < CAL_GAIN_LEN - 1; i++) {
        if (cal[CAL_GAIN_LEN - 1] != CAL_GAIN_VALID
            || std::abs(wrap_int16(cal[i]) - CAL_GAIN_UNITY) > CAL_GAIN_MAX_DEVIATION)
            cal[i] = CAL_GAIN_UNITY;
    }
}

unsigned int effective_timebase(const Settings &s)
{
    return s.divider ? DIVIDED_TIMEBASE : s.timebase;
}

uint32_t divider_for_rate(double rate)
{
    uint32_t approx = static_cast<uint32_t>(std::clamp<long>(
        std::lround(SAMPLE_CLOCK / rate), 1, std::numeric_limits<uint32_t>::max() - 1));
    uint32_t best = 1;
    double best_err = std::fabs(SAMPLE_CLOCK - rate);
    for (uint32_t d = std::max<uint32_t>(approx, 2) - 1; d <= approx + 1; d++) {
        double err = std::fabs(SAMPLE_CLOCK / effective_divider(d) - rate);
        if (err < best_err) {
            best = d;
            best_err = err;
        }
    }
    // D = 2 and 3 are not neighbours of a large approximation; check them too.
    for (uint32_t d = 2; d <= 3; d++) {
        double err = std::fabs(SAMPLE_CLOCK / effective_divider(d) - rate);
        if (err < best_err) {
            best = d;
            best_err = err;
        }
    }
    return best;
}

double capture_rate(const Settings &s)
{
    if (s.divider)
        return SAMPLE_CLOCK / effective_divider(s.divider);
    return sample_rate(s.timebase, sampling_mode(s.mask, s.timebase));
}

std::vector<Command> build_configure(const Settings &s, const Calibration &cal,
                                     uint16_t fpga_version, unsigned int pcb_number)
{
    std::vector<Command> cmds;
    uint8_t values[CHANNELS];
    int trim;
    uint32_t divider;

    if (!s.mask)
        return cmds;
    int mode = sampling_mode(s.mask, effective_timebase(s));

    if (fpga_version >= FPGA_NEW_PROTOCOL)
        cmd_bytes(add_cmd(cmds, 0), {0x0b, 0, 0, 0xe1, 0xf5, 0x05, 3, 0});
    else
        cmd_bytes(add_cmd(cmds, 0), {0x0b, 0, 0, 0xe1, 0xf5, 0x05});

    if (pcb_number == 105)
        trim = mode == 4 ? 55 : mode == 2 ? 10 : 0;
    else if (pcb_number == 106)
        trim = adc_trim(mode == 4 ? 0.95 : mode == 2 ? 1.08 : 1.1);
    else
        trim = mode == 4 ? 63 : mode == 2 ? 48 : 25;
    cmd_bytes(add_cmd(cmds, 0), {0x08, 0, 0, trim, 0, 0x55, 0x04, 0});

    cmd_window(add_cmd(cmds, 0), s, fpga_version, mode);
    add_adc_setup(cmds, s);

    if (s.divider)
        divider = s.divider;
    else
        divider = s.timebase >= 10
                          && static_cast<size_t>(s.timebase - 10) < sizeof(dividers) / sizeof(dividers[0])
                      ? dividers[s.timebase - 10]
                      : 1;
    Command &rate = add_cmd(cmds, 0);
    rate.data[0] = 0x0f;
    put_le32(&rate.data[2], divider - 1);
    rate.len = 6;

    cmd_window(add_cmd(cmds, 0), s, fpga_version, mode);

    for (int ch = 0; ch < CHANNELS; ch++) {
        int dc = s.coupling[ch] == DC;
        int high_range = s.vdiv[ch] > 8;
        int mid_range = s.vdiv[ch] > 5;
        // Bit 7 limits the bandwidth (Windows driver bCHBWLimit).
        values[ch] = (s.bandwidth_limit[ch] ? 1 : 0) << 7
                     | high_range << 6 | (1 - high_range) << 5 | mid_range << 4
                     | (1 - mid_range) << 3 | dc << 2 | 1 << 1;
    }
    cmd_bytes(add_cmd(cmds, 0), {0x08, 0, values[0], values[1], values[2], values[3], 1, 0});
    cmd_bytes(add_cmd(cmds, PAUSE_FRONTEND_MS),
              {0x08, 0, values[0] & 0x86, values[1] & 0x86, values[2] & 0x86, values[3] & 0x86, 1, 1});

    add_adc_setup(cmds, s);
    cmds[cmds.size() - ADC_SETUP_CMDS].pause_ms = PAUSE_FRONTEND_SETTLE_MS;

    cmd_channel_select(add_cmd(cmds, 0), s, mode);
    for (int ch = 0; ch < CHANNELS; ch++)
        cmd_channel_offset(add_cmd(cmds, 0), cal.offsets.data(), s, ch, mode);
    cmd_gain_calibration(add_cmd(cmds, 0), cal.gains.data(), s, mode);
    cmd_trigger_level(add_cmd(cmds, 0), s.trigger_level);

    if (s.pulse_width_ns) {
        // As the Windows driver's dsoHTSetTrigerMode (type 1) and
        // dsoHTSetPulseTriger: the width in 8 ns ticks with bounds of
        // +5 % and -5 %, each truncated.
        cmd_bytes(add_cmd(cmds, 0), {0x11, 0, 1, s.pulse_positive ? 1 : 0, 1, 0});
        uint64_t width = std::min(s.pulse_width_ns, PULSE_MAX_NS);
        auto ticks = static_cast<uint32_t>(width / PULSE_TICK_NS);
        Command &c = add_cmd(cmds, 0);
        cmd_bytes(c, {0x13, 0});
        put_le32(&c.data[2], ticks);
        put_le32(&c.data[6], static_cast<uint32_t>(ticks * 1.05));
        put_le32(&c.data[10], static_cast<uint32_t>(ticks * 0.95));
        c.data[14] = static_cast<uint8_t>(s.pulse_condition << 1);
        c.data[15] = 0;
        c.len = 16;
    } else {
        cmd_bytes(add_cmd(cmds, 0), {0x11, 0, 0, s.slope, 1, 0});
    }
    // Roll mode streams without waiting for a trigger, as in the SDK.
    cmd_bytes(add_cmd(cmds, 0), {0x03, 0, (s.auto_sweep || s.roll ? 1 : 0) | (s.roll ? 2 : 0), 0});

    return cmds;
}

int channels_read(uint8_t mask)
{
    int count = popcount4(mask);
    return count == 3 ? 4 : count;
}

// Longest seamless record per channel. The 64 KiB ring buffer is shared by
// the channels read; a record filling all of it starts with stale data
// (seen on hardware with 2 and 4 channels), one packet per channel less
// does not.
uint32_t max_depth(uint8_t mask)
{
    int n = channels_read(mask);
    return n ? ADDRESS_WRAP / n - DEPTH_STEP : 0;
}

// Plan one roll read from a pointer reply. Returns false when there is
// nothing to read; otherwise the buffer address and the samples per channel
// to read. Updates the state either way.
bool roll_step(RollState &state, int64_t pointer, uint8_t mask, uint32_t &address,
               uint32_t &count)
{
    int n = channels_read(mask);
    int64_t write = (pointer >> 16) & 0xffff;
    int64_t available = write >= state.last ? write - state.last
                                            : write + ADDRESS_WRAP - state.last;
    available -= available % n;
    if (available <= 1)
        return false;
    if (!state.started) {
        state.started = true;
        state.last = static_cast<uint32_t>(write);
        return false;
    }
    if (available > ROLL_MAX_SAMPLES * n) {
        available = ROLL_MAX_SAMPLES * n;
        write = state.last + available;
        if (write > ROLL_WRAP)
            write -= ROLL_WRAP;
    }
    int odd = available % 2;
    address = state.last;
    count = static_cast<uint32_t>(available / n - odd);
    state.last = static_cast<uint32_t>(write - odd);
    return count > 0;
}

// Bytes 0-1 trigger address, 2-3 write address, 4 phase. The SDK sums the
// low four bytes in a signed int and drops every capture whose write
// address is 0x8000 or above (a third of them on hardware); read unsigned.
int64_t parse_pointer(const uint8_t *reply)
{
    return static_cast<int64_t>(get_le32(reply)) | (static_cast<int64_t>(reply[4]) << 32);
}

uint32_t start_address(const Settings &s, int64_t pointer, uint16_t fpga_version)
{
    int64_t correction;

    int mode = sampling_mode(s.mask, effective_timebase(s));
    double scale = s.divider ? TICKS_PER_CLOCK * effective_divider(s.divider)
                             : timebase_scale(s.timebase, mode);
    int64_t lag = scale > 0 ? static_cast<int>(fpga_delay(fpga_version) / scale) : 0;
    double fraction = s.trigger_position / 100.0;
    int64_t write_pos = (pointer >> 16) & 0xffff;
    int64_t phase = (pointer >> 32) & 0xffff;
    int n = channels_read(s.mask);
    int64_t address = static_cast<int64_t>(write_pos - n * ((1.0 - fraction) * s.depth
                                                             + fraction * s.depth));
    if (address < 0)
        address += ADDRESS_WRAP;
    phase = (7 - phase) & 7;
    if (n == 1)
        correction = phase & 7;
    else if (n == 2)
        correction = (phase & 3) - 4;
    else if (n == 4)
        correction = (phase & 1) - 6;
    else
        correction = 0;
    address = address + correction * n - lag * n;
    if (address < 0)
        address += ADDRESS_WRAP;
    return static_cast<uint32_t>(address);
}

uint8_t code_from_raw(uint8_t raw)
{
    int code = wrap_int16(static_cast<int>(256.0 * (raw - ADC_RAW_LOW) / ADC_RAW_SPAN + 0.5));
    return static_cast<uint8_t>(std::clamp(code, 0, 255));
}

float volts_per_code(unsigned int vdiv, float probe)
{
    return vdiv_volts[vdiv] * probe / CODES_PER_DIV;
}

} // namespace h6xx4
