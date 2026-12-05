// SPDX-License-Identifier: GPL-3.0-or-later
//
// Compares the C++ protocol port with the C original of the libsigrok driver
// (tests/reference) on generated inputs. Covers what the recorded vectors do
// not: every channel mask, record lengths, FPGA and PCB versions, sweep,
// slope, roll, peak detection, bandwidth limit, clock dividers and arbitrary
// calibration tables.

#include <h6xx4/protocol.h>
#include "reference.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>

namespace {

constexpr int DEFAULT_ITERATIONS = 200000;
constexpr uint64_t DEFAULT_SEED = 0x6254bd;

std::mt19937_64 rng;
int failures = 0;

uint64_t uniform(uint64_t low, uint64_t high)
{
    return std::uniform_int_distribution<uint64_t>(low, high)(rng);
}

template <typename T>
T pick(std::initializer_list<T> values)
{
    return values.begin()[uniform(0, values.size() - 1)];
}

void fail(const std::string &what)
{
    if (failures < 20)
        std::printf("%s\n", what.c_str());
    failures++;
}

struct Pair {
    h6xx4::Settings port;
    h6xx4_settings ref;
};

Pair random_settings()
{
    Pair p{};
    auto &s = p.port;
    s.mask = static_cast<uint8_t>(uniform(0, 15));
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        s.vdiv[ch] = static_cast<uint8_t>(uniform(0, h6xx4::NUM_VDIVS - 1));
        s.coupling[ch] = static_cast<uint8_t>(uniform(0, 2));
        s.level[ch] = static_cast<uint8_t>(uniform(0, 255));
        s.bandwidth_limit[ch] = uniform(0, 1);
    }
    s.timebase = static_cast<uint8_t>(uniform(0, h6xx4::NUM_TIMEBASES - 1));
    s.auto_sweep = uniform(0, 1);
    s.slope = static_cast<uint8_t>(uniform(0, 1));
    s.trigger_source = static_cast<uint8_t>(uniform(0, h6xx4::CHANNELS - 1));
    s.trigger_level = static_cast<uint8_t>(uniform(0, 255));
    s.trigger_position = static_cast<uint8_t>(uniform(0, 100));
    switch (uniform(0, 2)) {
    case 0:
        s.depth = pick<uint32_t>({4096, 8192, 15872, 32256, 65024});
        break;
    case 1:
        s.depth = static_cast<uint32_t>(uniform(1, 128) * h6xx4::DEPTH_STEP);
        break;
    default:
        s.depth = static_cast<uint32_t>(uniform(1, 70000));
        break;
    }
    s.roll = uniform(0, 3) == 0;
    s.peak_detect = uniform(0, 1);
    switch (uniform(0, 3)) {
    case 0:
        s.divider = pick<uint32_t>({1, 2, 3, 4});
        break;
    case 1:
        s.divider = static_cast<uint32_t>(uniform(1, 1000000000));
        break;
    default:
        s.divider = 0;
        break;
    }

    auto &r = p.ref;
    r.mask = s.mask;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        r.vdiv[ch] = s.vdiv[ch];
        r.coupling[ch] = s.coupling[ch];
        r.level[ch] = s.level[ch];
        r.bandwidth_limit[ch] = s.bandwidth_limit[ch];
    }
    r.timebase = s.timebase;
    r.auto_sweep = s.auto_sweep;
    r.slope = s.slope;
    r.trigger_source = s.trigger_source;
    r.trigger_level = s.trigger_level;
    r.trigger_position = s.trigger_position;
    r.depth = s.depth;
    r.roll = s.roll;
    r.peak_detect = s.peak_detect;
    r.divider = s.divider;
    return p;
}

void random_calibration(h6xx4::Calibration &port, h6xx4_calibration &ref)
{
    // Offsets around the real tables' range, gains near and far from unity,
    // valid or invalid markers; sanitized as the device does on open.
    for (auto &v : port.offsets)
        v = static_cast<uint16_t>(uniform(0, 1) ? uniform(0, 65535) : uniform(8000, 60000));
    for (auto &v : port.gains)
        v = static_cast<uint16_t>(uniform(0, 3) ? uniform(1024 - 200, 1024 + 200) : uniform(0, 65535));
    if (uniform(0, 3))
        port.offsets.back() = 0xFBCF;
    if (uniform(0, 3))
        port.gains.back() = 0xFACF;
    std::memcpy(ref.offsets, port.offsets.data(), sizeof(ref.offsets));
    std::memcpy(ref.gains, port.gains.data(), sizeof(ref.gains));

    h6xx4::sanitize_offsets(port.offsets.data());
    h6xx4::sanitize_gains(port.gains.data());
    h6xx4_sanitize_offsets(ref.offsets);
    h6xx4_sanitize_gains(ref.gains);
    if (std::memcmp(ref.offsets, port.offsets.data(), sizeof(ref.offsets)))
        fail("sanitize_offsets differs");
    if (std::memcmp(ref.gains, port.gains.data(), sizeof(ref.gains)))
        fail("sanitize_gains differs");
}

std::string describe(const h6xx4::Settings &s, uint16_t fpga, unsigned int pcb)
{
    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "mask %u vdiv %u/%u/%u/%u tb %u div %u depth %u pos %u roll %d auto %d fpga %04x pcb %u",
                  s.mask, s.vdiv[0], s.vdiv[1], s.vdiv[2], s.vdiv[3], s.timebase, s.divider, s.depth,
                  s.trigger_position, s.roll, s.auto_sweep, fpga, pcb);
    return buf;
}

void compare_configure(const Pair &p, const h6xx4::Calibration &cal, const h6xx4_calibration &ref_cal,
                       uint16_t fpga, unsigned int pcb)
{
    h6xx4_cmd ref_cmds[H6XX4_MAX_CMDS];
    int n = h6xx4_build_configure(&p.ref, &ref_cal, fpga, pcb, ref_cmds);
    auto cmds = h6xx4::build_configure(p.port, cal, fpga, pcb);
    if (static_cast<size_t>(n) != cmds.size()) {
        fail("command count " + std::to_string(cmds.size()) + " vs " + std::to_string(n) + ": "
             + describe(p.port, fpga, pcb));
        return;
    }
    for (int i = 0; i < n; i++) {
        const auto &c = cmds[i];
        const auto &r = ref_cmds[i];
        if (c.len != r.len || c.pause_ms != r.pause_ms || std::memcmp(c.data.data(), r.data, r.len)) {
            fail("command " + std::to_string(i) + " differs: " + describe(p.port, fpga, pcb));
            return;
        }
    }
}

void compare_addresses(const Pair &p, uint16_t fpga)
{
    if (!p.port.mask)
        return;
    for (int k = 0; k < 4; k++) {
        int64_t pointer = static_cast<int64_t>(uniform(0, (1ULL << 40) - 1));
        uint32_t a = h6xx4::start_address(p.port, pointer, fpga);
        uint32_t b = h6xx4_start_address(&p.ref, pointer, fpga);
        if (a != b)
            fail("start_address " + std::to_string(a) + " vs " + std::to_string(b) + " at pointer "
                 + std::to_string(pointer) + ": " + describe(p.port, fpga, 0));
    }
}

void compare_roll(uint8_t mask)
{
    if (!mask)
        return;
    h6xx4::RollState port;
    h6xx4_roll_state ref{};
    int64_t write = static_cast<int64_t>(uniform(0, 65535));
    for (int k = 0; k < 20; k++) {
        // Mostly small advances like a running roll capture, sometimes a wrap
        // or a jump past the read limit.
        write = (write + static_cast<int64_t>(uniform(0, 3) ? uniform(0, 3000) : uniform(0, 65535))) % 65536;
        int64_t pointer = write << 16 | static_cast<int64_t>(uniform(0, 65535))
                          | static_cast<int64_t>(uniform(0, 255)) << 32;
        uint32_t pa = 0, pc = 0, ra = 0, rc = 0;
        bool p = h6xx4::roll_step(port, pointer, mask, pa, pc);
        bool r = h6xx4_roll_step(&ref, pointer, mask, &ra, &rc);
        if (p != static_cast<bool>(r) || port.last != ref.last || port.started != static_cast<bool>(ref.started)
            || (p && (pa != ra || pc != rc))) {
            fail("roll_step differs for mask " + std::to_string(mask) + " at pointer " + std::to_string(pointer));
            return;
        }
    }
}

void compare_scalars()
{
    for (int raw = 0; raw < 256; raw++)
        if (h6xx4::code_from_raw(static_cast<uint8_t>(raw)) != h6xx4_code_from_raw(static_cast<uint8_t>(raw)))
            fail("code_from_raw(" + std::to_string(raw) + ") differs");

    for (unsigned int vdiv = 0; vdiv < h6xx4::NUM_VDIVS; vdiv++)
        for (float probe : {1.0f, 10.0f, 20.0f, 50.0f, 100.0f, 500.0f, 1000.0f}) {
            float a = h6xx4::volts_per_code(vdiv, probe);
            float b = h6xx4_volts_per_code(vdiv, probe);
            if (std::memcmp(&a, &b, sizeof(a)))
                fail("volts_per_code(" + std::to_string(vdiv) + ", " + std::to_string(probe) + ") differs");
        }

    for (int mask = 0; mask < 16; mask++) {
        if (h6xx4::channels_read(mask) != h6xx4_channels_read(mask))
            fail("channels_read differs for mask " + std::to_string(mask));
        if (h6xx4::max_depth(mask) != h6xx4_max_depth(mask))
            fail("max_depth differs for mask " + std::to_string(mask));
        for (unsigned int tb = 0; tb < h6xx4::NUM_TIMEBASES; tb++) {
            int mode = h6xx4::sampling_mode(mask, tb);
            if (mode != h6xx4_sampling_mode(mask, tb))
                fail("sampling_mode differs");
            for (int m : {0, 1, 2, 4})
                if (h6xx4::sample_rate(tb, m) != h6xx4_sample_rate(tb, m))
                    fail("sample_rate differs");
        }
    }

    for (unsigned int i = 0; i < h6xx4::NUM_VDIVS; i++)
        if (h6xx4::vdivs[i][0] != h6xx4_vdivs[i][0] || h6xx4::vdivs[i][1] != h6xx4_vdivs[i][1])
            fail("vdiv table differs at " + std::to_string(i));
    for (unsigned int i = 0; i < h6xx4::NUM_TIMEBASES; i++)
        if (h6xx4::timebases[i][0] != h6xx4_timebases[i][0] || h6xx4::timebases[i][1] != h6xx4_timebases[i][1])
            fail("timebase table differs at " + std::to_string(i));
}

void compare_random_scalars()
{
    double rate = std::uniform_real_distribution<double>(0.1, 3e8)(rng);
    if (uniform(0, 1))
        rate = h6xx4::SAMPLE_CLOCK / static_cast<double>(uniform(1, 5000));
    if (h6xx4::divider_for_rate(rate) != h6xx4_divider_for_rate(rate))
        fail("divider_for_rate(" + std::to_string(rate) + ") differs");

    uint8_t field[6];
    for (auto &b : field)
        b = static_cast<uint8_t>(uniform(0, 3) ? uniform('0', '9') : uniform(0, 255));
    if (h6xx4::pcb_number(field, sizeof(field)) != h6xx4_pcb_number(field, sizeof(field)))
        fail("pcb_number differs");

    uint8_t reply[5];
    for (auto &b : reply)
        b = static_cast<uint8_t>(uniform(0, 255));
    if (h6xx4::parse_pointer(reply) != h6xx4_parse_pointer(reply))
        fail("parse_pointer differs");
}

} // namespace

int main(int argc, char **argv)
{
    int iterations = argc > 1 ? std::atoi(argv[1]) : DEFAULT_ITERATIONS;
    uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 0) : DEFAULT_SEED;
    rng.seed(seed);

    compare_scalars();

    h6xx4::Calibration cal;
    h6xx4_calibration ref_cal;
    int dual_single_ch2_ch4 = 0, two_channels_mixed_vdiv = 0, with_divider = 0, roll = 0;
    for (int i = 0; i < iterations; i++) {
        if (i % 1000 == 0)
            random_calibration(cal, ref_cal);
        Pair p = random_settings();
        uint16_t fpga = pick<uint16_t>({0xA00A, 0xA00B, 0xB001, 0xB002, 0xD001,
                                        static_cast<uint16_t>(uniform(0, 65535))});
        unsigned int pcb = pick<unsigned int>({105, 106, 0, 107});

        int mode = h6xx4::sampling_mode(p.port.mask, h6xx4::effective_timebase(p.port));
        if (mode == 2 && (p.port.mask == 0b0010 || p.port.mask == 0b1000))
            dual_single_ch2_ch4++;
        if (__builtin_popcount(p.port.mask) == 2) {
            int a = __builtin_ctz(p.port.mask), b = 31 - __builtin_clz(p.port.mask);
            if (p.port.vdiv[a] != p.port.vdiv[b])
                two_channels_mixed_vdiv++;
        }
        with_divider += p.port.divider != 0;
        roll += p.port.roll;

        compare_configure(p, cal, ref_cal, fpga, pcb);
        compare_addresses(p, fpga);
        compare_random_scalars();
        if (i % 10 == 0)
            compare_roll(p.port.mask);
    }

    std::printf("seed %#llx, %d configurations (dual mode one channel CH2/CH4: %d, two channels"
                " with different V/div: %d, divider: %d, roll: %d), %d failures\n",
                static_cast<unsigned long long>(seed), iterations, dual_single_ch2_ch4,
                two_channels_mixed_vdiv, with_divider, roll, failures);
    if (iterations >= 10000 && (dual_single_ch2_ch4 < 100 || two_channels_mixed_vdiv < 100)) {
        std::printf("coverage too low for the cases the vectors miss\n");
        return 1;
    }
    return failures ? 1 : 0;
}
