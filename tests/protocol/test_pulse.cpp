// SPDX-License-Identifier: GPL-3.0-or-later
//
// Pulse-width trigger commands against the bytes the Python tool
// (hantek6254-linux, protocol.cmd_trigger_mode and cmd_pulse_width) sends;
// the libsigrok driver has no pulse-width trigger to compare with.

#include <h6xx4/protocol.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace h6xx4;

namespace {

int failures = 0;

void check(bool ok, const std::string &what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        failures++;
    }
}

std::vector<uint8_t> bytes(const Command &c)
{
    return {c.data.begin(), c.data.begin() + c.len};
}

// The commands that start with this byte.
std::vector<std::vector<uint8_t>> commands(const Settings &s, uint8_t first)
{
    std::vector<std::vector<uint8_t>> out;
    for (const auto &c : build_configure(s, Calibration{}, 0xd001, 106))
        if (c.len && c.data[0] == first)
            out.push_back(bytes(c));
    return out;
}

Settings settings(uint64_t width, uint8_t condition, bool positive)
{
    Settings s;
    s.mask = 1;
    s.timebase = 17;
    s.depth = 4096;
    s.pulse_width_ns = width;
    s.pulse_condition = condition;
    s.pulse_positive = positive;
    return s;
}

} // namespace

int main()
{
    struct Case {
        uint64_t width;
        uint8_t condition;
        std::vector<uint8_t> expected;
    } cases[] = {
        {100'000'000, PULSE_EQUAL, {0x13, 0, 0x20, 0xbc, 0xbe, 0, 0x88, 0x45, 0xc8, 0, 0xb8, 0x32, 0xb5, 0, 0, 0}},
        {900'000'000, PULSE_LONGER, {0x13, 0, 0x20, 0x9d, 0xb4, 6, 0xc8, 0x71, 0x0a, 7, 0x78, 0xc8, 0x5e, 6, 4, 0}},
        {1000, PULSE_SHORTER, {0x13, 0, 0x7d, 0, 0, 0, 0x83, 0, 0, 0, 0x76, 0, 0, 0, 6, 0}},
        {8, PULSE_NOT_EQUAL, {0x13, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 2, 0}},
    };
    for (const auto &c : cases) {
        auto width = commands(settings(c.width, c.condition, true), 0x13);
        check(width.size() == 1 && width[0] == c.expected, "pulse width command for " + std::to_string(c.width) + " ns");
    }

    auto mode = commands(settings(100'000'000, PULSE_EQUAL, true), 0x11);
    check(mode.size() == 1 && mode[0] == std::vector<uint8_t>{0x11, 0, 1, 1, 1, 0}, "positive pulse trigger mode");
    mode = commands(settings(100'000'000, PULSE_EQUAL, false), 0x11);
    check(mode.size() == 1 && mode[0] == std::vector<uint8_t>{0x11, 0, 1, 0, 1, 0}, "negative pulse trigger mode");

    // Without a width: the edge trigger, no width command.
    auto edge = settings(0, PULSE_EQUAL, true);
    edge.slope = 1;
    mode = commands(edge, 0x11);
    check(mode.size() == 1 && mode[0] == std::vector<uint8_t>{0x11, 0, 0, 1, 1, 0}, "edge trigger mode");
    check(commands(edge, 0x13).empty(), "no width command for the edge trigger");

    // Widths beyond the 32-bit upper bound are limited to it.
    auto widest = commands(settings(PULSE_MAX_NS * 2, PULSE_EQUAL, true), 0x13);
    uint32_t upper = widest.empty() ? 0 : uint32_t(widest[0][6] | widest[0][7] << 8 | widest[0][8] << 16 | uint32_t(widest[0][9]) << 24);
    check(upper >= 0xFFFFFF00u, "the upper bound stays within 32 bits");

    if (failures == 0)
        std::printf("ok\n");
    return failures ? 1 : 0;
}
