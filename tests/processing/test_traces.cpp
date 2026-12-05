// SPDX-License-Identifier: GPL-3.0-or-later

#include "processing/traces.h"

#include <cmath>
#include <cstdio>
#include <string>

using namespace processing;

namespace {

int failures = 0;

void check(bool ok, const std::string &what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        failures++;
    }
}

bool near(double a, double b)
{
    return std::fabs(a - b) < 1e-4;
}

h6xx4::Frame ramp_frame(uint32_t depth, uint8_t position)
{
    h6xx4::Frame f;
    f.settings.mask = 0b1001;
    f.settings.depth = depth;
    f.settings.trigger_position = position;
    for (int ch : {0, 3}) {
        f.codes[ch].resize(depth);
        for (uint32_t i = 0; i < depth; i++)
            f.codes[ch][i] = static_cast<uint8_t>(i % 256);
    }
    return f;
}

} // namespace

int main()
{
    // 4096 samples, trigger at 50 %, 250 samples per div: the screen shows
    // about samples 2048 - 1250 .. 2048 + 1250 with the trigger sample at x = 0.
    auto f = ramp_frame(4096, 50);
    auto t = traces(f, {250, 0.5, false});
    check(t[1].empty() && t[2].empty(), "disabled channels have no trace");
    check(t[0].size() >= 2 * 2501 && t[0].size() <= 2 * 2504, "points on screen plus one beyond each edge");
    check(t[0][0] <= -5.0 + 1e-6 && t[0][2] > -5.0 - 1e-6, "first point at or just beyond the left edge");
    size_t n = t[0].size();
    check(t[0][n - 2] >= 5.0 - 1e-6 && t[0][n - 4] < 5.0 + 1e-6, "last point at or just beyond the right edge");
    bool at_zero = false;
    for (size_t k = 0; k < n; k += 2)
        if (near(t[0][k], 0.0)) {
            at_zero = near(t[0][k + 1], (2048 % 256 - 128) / 31.0);
            break;
        }
    check(at_zero, "trigger sample at x = 0 with y = (code - 128) / 31 divisions");

    // Trigger at 10 % of the record shown at 10 % of the screen width.
    f = ramp_frame(4096, 10);
    t = traces(f, {250, 0.1, false});
    long ti = trigger_index(4096, 10);
    check(ti == 409, "trigger index");
    bool found = false;
    for (size_t k = 0; k < t[3].size(); k += 2)
        if (near(t[3][k], -4.0)) {
            found = true;
            break;
        }
    check(found, "a sample sits at x = -4 (10 % of the width)");

    // Whole record on screen (409.6 samples per div).
    f = ramp_frame(4096, 50);
    t = traces(f, {409.6, 0.5, false});
    check(t[0].size() == 2 * 4096 && near(t[0][0], -5.0) && near(t[0][2 * 4095], 5.0 - 1 / 409.6),
          "record exactly on screen");

    // Roll: newest sample at the right edge.
    f = ramp_frame(100, 50);
    t = traces(f, {50, 0, true});
    check(t[0].size() == 2 * 100 && near(t[0][2 * 99], 5.0) && near(t[0][0], 5.0 - 99 / 50.0), "roll alignment");

    std::printf("trace tests: %d failures\n", failures);
    return failures ? 1 : 0;
}
