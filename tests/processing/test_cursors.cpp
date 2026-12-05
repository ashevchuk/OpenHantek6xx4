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
    auto scale = voltageScale(f, {200, 0.5, false}, 3, 10);
    check(scale.valid, "scale of an enabled channel is valid");
    check(near(scale.x_per_div, 200e-6), "seconds per division");
    check(near(scale.x_zero, 0), "trigger at the centre");
    check(near(scale.y_per_div, 1.0), "volts per division at the probe tip");
    check(near(scale.y_zero, -1), "0 V one division below the centre");

    // Markers one period of a 1 kHz signal apart, from 0 V to 2 V.
    Cursor c;
    c.shape = CursorShape::Both;
    c.x = {0, 5};
    c.y = {-1, 1};
    auto r = cursorReadout(c, scale);
    check(near(r.x[0], 0) && near(r.x[1], 1e-3), "marker times from the trigger");
    check(near(r.dx, 1e-3), "delta t is one period");
    check(near(r.inverse, 1000), "1 / delta t is 1 kHz");
    check(near(r.y[0], 0) && near(r.y[1], 2), "marker voltages");
    check(near(r.dy, 2), "delta V");

    // Markers in reverse order: negative deltas, positive frequency.
    std::swap(c.x[0], c.x[1]);
    std::swap(c.y[0], c.y[1]);
    r = cursorReadout(c, scale);
    check(near(r.dx, -1e-3) && near(r.inverse, 1000) && near(r.dy, -2), "reversed markers");

    // Trigger at 10 %: t = 0 at x = -4.
    scale = voltageScale(f, {200, 0.1, false}, 3, 10);
    check(near(scale.x_zero, -4), "trigger at 10 % of the width");
    c.x = {-4, -3};
    r = cursorReadout(c, scale);
    check(near(r.x[0], 0) && near(r.x[1], 200e-6), "times from a trigger off the centre");

    // Roll: the newest sample at the right edge is t = 0.
    scale = voltageScale(f, {200, 0.5, true}, 3, 10);
    check(near(scale.x_zero, 5), "roll: t = 0 at the right edge");
    c.x = {5, 0};
    r = cursorReadout(c, scale);
    check(near(r.x[0], 0) && near(r.x[1], -1e-3), "roll: times before the newest sample");

    // Coinciding time markers have no frequency.
    c.x = {1, 1};
    check(cursorReadout(c, scale).inverse == 0, "no frequency for delta t of 0");

    check(!voltageScale(f, {200, 0.5, false}, 0, 1).valid, "channel without samples has no scale");
    check(!voltageScale(frame(0, 128), {200, 0.5, false}, 3, 1).valid, "no scale without a sample rate");

    // Spectrum: 0 Hz at the left edge, 0 dBV at the top.
    Measurements m;
    m.spectrum.resize(2049);
    m.spectrum_interval = 305.17578125; // 1.25 MSa/s, 4096 samples
    scale = spectrumScale(m, 20, 1000);
    check(scale.valid && near(scale.x_per_div, 1000) && near(scale.x_zero, -5), "spectrum at 1 kHz/div");
    check(near(scale.y_per_div, 20) && near(scale.y_zero, 4), "spectrum at 20 dB/div from 0 dBV");
    c.x = {-4, -2};
    c.y = {4, 3};
    r = cursorReadout(c, scale);
    check(near(r.x[0], 1000) && near(r.x[1], 3000) && near(r.dx, 2000), "spectrum frequencies");
    check(near(r.y[0], 0) && near(r.y[1], -20) && near(r.dy, -20), "spectrum levels");
    scale = spectrumScale(m, 20, 0);
    check(near(scale.x_per_div, 62500), "full spectrum: half the sample rate over the width");
    check(!spectrumScale(Measurements{}, 20, 0).valid, "no spectrum, no scale");

    // All cursors of a frame: CH4 only, its spectrum shown.
    std::array<Measurements, h6xx4::CHANNELS> all{};
    all[3] = m;
    auto scales = cursorScales(f, {200, 0.5, false}, {1, 1, 1, 10}, all, {false, false, false, true}, 20, 1000);
    check(!scales[voltageCursor(0)].valid && scales[voltageCursor(3)].valid, "voltage scales of enabled channels");
    check(scales[spectrumCursor(3)].valid && !scales[spectrumCursor(0)].valid, "spectrum scales of shown spectra");
    check(scales[MARKERS].valid && near(scales[MARKERS].x_per_div, 200e-6), "markers take the time scale");
    check(cursorChannel(voltageCursor(2)) == 2 && cursorChannel(spectrumCursor(2)) == 2, "cursor channels");
    check(!isSpectrumCursor(voltageCursor(3)) && isSpectrumCursor(spectrumCursor(0)), "spectrum cursors");
    auto d = defaultCursors();
    check(d[MARKERS].shape == CursorShape::Time && near(d[MARKERS].x[0], -5) && near(d[MARKERS].x[1], 5),
          "markers start at the screen edges");

    // Wheel: shift by 0.1 div per click, stop at the edges.
    std::array<double, 2> x{1, -1};
    wheelMarkers(x, 1, false, false);
    check(near(x[0], -0.9) && near(x[1], 1.1), "wheel orders and shifts the markers");
    wheelMarkers(x, 1, false, true);
    check(near(x[0], -0.89) && near(x[1], 1.11), "fine shift is a tenth");
    x = {3, 4.95};
    wheelMarkers(x, 1, false, false);
    check(near(x[0], 3.05) && near(x[1], 5), "shift stops at the right edge");
    x = {-2, 2};
    wheelMarkers(x, 1, true, false);
    check(near(x[0], -1.9) && near(x[1], 1.9), "narrow by a step at each side");
    wheelMarkers(x, -2, true, false);
    check(near(x[0], -2.1) && near(x[1], 2.1), "widen");
    x = {-4.95, 4.95};
    wheelMarkers(x, -1, true, false);
    check(near(x[0], -5) && near(x[1], 5), "widening stops at the edges");
    x = {0.5, 0.52};
    wheelMarkers(x, 1, true, false);
    check(near(x[0], 0.5) && near(x[1], 0.52), "narrowest pair stays");

    // A moved view moves t = 0 by the offset.
    check(near(voltageScale(f, {200, 0.5, false, 1.5}, 3, 10).x_zero, -1.5), "moved view: t = 0 moves");
    check(near(voltageScale(f, {200, 0.5, true, 1.5}, 3, 10).x_zero, 5), "roll ignores the offset");

    // Inverted channel: voltage readouts change sign.
    {
        auto inv = voltageScale(f, {200, 0.5, false}, 3, -10);
        check(near(inv.y_per_div, -1.0), "inverted: negative volts per division");
    }

    if (failures == 0)
        std::printf("ok\n");
    return failures ? 1 : 0;
}
