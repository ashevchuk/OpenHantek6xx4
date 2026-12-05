// SPDX-License-Identifier: GPL-3.0-or-later

#include "processing/cursors.h"

#include <algorithm>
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
    return std::fabs(a - b) <= 1e-9 * std::max(1.0, std::fabs(b));
}

constexpr int VDIV_100MV = 5;
constexpr int ONE_DIV = 31; // screen codes per division

h6xx4::Frame frame(double rate, uint8_t level)
{
    h6xx4::Frame f;
    f.sample_rate = rate;
    f.settings.vdiv[3] = VDIV_100MV;
    f.settings.level[3] = level;
    f.codes[3].resize(4096);
    return f;
}

} // namespace

int main()
{
    // 1 MSa/s at 200 samples per division (200 us/div), trigger in the
    // middle; CH4 at 100 mV/div with a x10 probe and 0 V one division below
    // the centre.
    auto f = frame(1e6, h6xx4::SCREEN_CENTER_CODE - ONE_DIV);
    auto scale = cursorScale(f, {200, 0.5, false}, 3, 10);
    check(scale.valid, "scale of an enabled channel is valid");
    check(near(scale.seconds_per_div, 200e-6), "seconds per division");
    check(near(scale.time_zero_x, 0), "trigger at the centre");
    check(near(scale.volts_per_div, 1.0), "volts per division at the probe tip");
    check(near(scale.zero_y, -1), "0 V one division below the centre");

    // Markers one period of a 1 kHz signal apart, from 0 V to 2 V.
    Cursor c;
    c.shape = CursorShape::Both;
    c.x = {0, 5};
    c.y = {-1, 1};
    auto r = cursorReadout(c, scale);
    check(near(r.t[0], 0) && near(r.t[1], 1e-3), "marker times from the trigger");
    check(near(r.dt, 1e-3), "delta t is one period");
    check(near(r.frequency, 1000), "1 / delta t is 1 kHz");
    check(near(r.v[0], 0) && near(r.v[1], 2), "marker voltages");
    check(near(r.dv, 2), "delta V");

    // Markers in reverse order: negative deltas, positive frequency.
    std::swap(c.x[0], c.x[1]);
    std::swap(c.y[0], c.y[1]);
    r = cursorReadout(c, scale);
    check(near(r.dt, -1e-3) && near(r.frequency, 1000) && near(r.dv, -2), "reversed markers");

    // Trigger at 10 %: t = 0 at x = -4.
    scale = cursorScale(f, {200, 0.1, false}, 3, 10);
    check(near(scale.time_zero_x, -4), "trigger at 10 % of the width");
    c.x = {-4, -3};
    r = cursorReadout(c, scale);
    check(near(r.t[0], 0) && near(r.t[1], 200e-6), "times from a trigger off the centre");

    // Roll: the newest sample at the right edge is t = 0.
    scale = cursorScale(f, {200, 0.5, true}, 3, 10);
    check(near(scale.time_zero_x, 5), "roll: t = 0 at the right edge");
    c.x = {5, 0};
    r = cursorReadout(c, scale);
    check(near(r.t[0], 0) && near(r.t[1], -1e-3), "roll: times before the newest sample");

    // Coinciding time markers have no frequency.
    c.x = {1, 1};
    check(cursorReadout(c, scale).frequency == 0, "no frequency for delta t of 0");

    check(!cursorScale(f, {200, 0.5, false}, 0, 1).valid, "channel without samples has no scale");
    check(!cursorScale(frame(0, 128), {200, 0.5, false}, 3, 1).valid, "no scale without a sample rate");

    if (failures == 0)
        std::printf("ok\n");
    return failures ? 1 : 0;
}
