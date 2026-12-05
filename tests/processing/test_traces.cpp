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
    long ti = trigger_index(4096, 10, 0);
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

    // Moving the view: 4096 samples, trigger at 50 %, 250 samples per div;
    // the record spans x from -8.192 to 8.188, the screen -5..5.
    {
        auto g = ramp_frame(4096, 50);
        ScreenWindow moved{250, 0.5, false, 2.0};
        auto e = recordExtent(4096, 4096, 50, 0, {250, 0.5, false});
        check(near(e.first, -8.192) && near(e.last, -8.192 + 4095 / 250.0), "record extent");
        auto [lo, hi] = offsetLimits(e);
        check(near(lo, -3.192) && near(hi, 3.188), "offset limits keep the screen in the record");
        auto t0 = traces(g, {250, 0.5, false}), t1 = traces(g, moved);
        // The view moved by 2 divisions shows the samples 500 later.
        auto r0 = screenRange(g, 0, {250, 0.5, false}), r1 = screenRange(g, 0, moved);
        check(r1.first == r0.first + 500 && r1.second == std::min(4095L, r0.second + 500), "moved by 500 samples");
        check(near(t1[0][0], t0[0][0] + 500 / 250.0 - 2.0), "x of the first drawn sample");
        auto roll = recordExtent(1000, 4096, 50, 0, {250, 0.5, true, 2.0});
        check(near(roll.last, 5), "roll: the newest sample at the right edge");
        auto [rlo, rhi] = offsetLimits(recordExtent(1000, 1000, 50, 0, {250, 0.5, false}));
        check(near(rlo, 0) && near(rhi, 0), "a record shorter than the screen cannot move");
    }

    // Trigger latency: at 1 GSa/s the level is crossed 8 samples before the
    // configured trigger position, and that sample is drawn at x = 0.
    {
        check(trigger_index(4096, 50, 1e9) == 2040 && trigger_index(4096, 50, 500e6) == 2044
                  && trigger_index(4096, 50, 1e6) == 2048,
              "trigger index corrected by the latency in whole samples");
        auto g = ramp_frame(4096, 50);
        g.sample_rate = 1e9;
        auto t = traces(g, {250, 0.5, false});
        bool at_zero = false;
        for (size_t k = 0; k < t[0].size(); k += 2)
            if (near(t[0][k], 0.0)) {
                at_zero = near(t[0][k + 1], (2040 % 256 - 128) / 31.0);
                break;
            }
        check(at_zero, "the sample at the trigger crossing is drawn at x = 0");
    }

    // X-Y: CH1 against CH4, the samples on screen of the Y-T view.
    {
        auto g = ramp_frame(4096, 50);
        ScreenWindow w{250, 0.5, false};
        auto xy = xyTrace(g, 0, 3, w);
        auto range = screenRange(g, 0, w);
        bool diagonal = xy.size() == 2 * size_t(range.second - range.first + 1);
        for (size_t k = 0; diagonal && k < xy.size(); k += 2) {
            long i = range.first + long(k / 2);
            diagonal = near(xy[k], (i % 256 - 128) / 31.0) && near(xy[k + 1], xy[k]);
        }
        check(diagonal, "x-y of equal channels is the diagonal, one point per sample on screen");
        g.settings.level[3] = 128;
        w.invert[3] = true;
        xy = xyTrace(g, 0, 3, w);
        check(!xy.empty() && near(xy[1], -xy[0]) && near(xy[3], -xy[2]), "an inverted y channel is mirrored");
    }

    // Interpolation. A sine of 100 codes amplitude, 4 samples per period, at
    // 2 samples per division (trigger in the middle of 4096 samples).
    {
        constexpr double PI = 3.14159265358979323846;
        h6xx4::Frame g;
        g.settings.depth = 4096;
        g.settings.trigger_position = 50;
        g.codes[0].resize(4096);
        auto value = [&](double k) { return 128 + 100 * std::sin(2 * PI * k / 4 + 0.3); };
        for (int k = 0; k < 4096; k++)
            g.codes[0][k] = uint8_t(std::lround(value(k)));
        ScreenWindow w{2, 0.5, false};
        auto linear = traces(g, w, Interpolation::Linear)[0];
        auto sinc = traces(g, w, Interpolation::Sinc)[0];
        auto step = traces(g, w, Interpolation::Step)[0];
        check(sinc.size() > 20 * linear.size(), "sinc adds points between sparse samples");
        double worst = 0;
        for (size_t i = 0; i + 1 < sinc.size(); i += 2) {
            double k = 2048 + sinc[i] * 2; // sample position of this x
            double code = sinc[i + 1] * h6xx4::CODES_PER_DIV + h6xx4::SCREEN_CENTER_CODE;
            worst = std::max(worst, std::fabs(code - value(k)));
        }
        check(worst < 3, "sinc follows the sine between samples: worst " + std::to_string(worst) + " codes");
        check(step.size() == 2 * linear.size() - 2, "step holds each sample until the next");
        bool held = true;
        for (size_t i = 0; i + 3 < step.size(); i += 4)
            held = held && step[i + 1] == step[i + 3] && step[i + 2] == step[i + 4 < step.size() ? i + 4 : i + 2];
        check(held, "step: flat to the next sample's x");

        ScreenWindow dense{250, 0.5, false};
        check(traces(g, dense, Interpolation::Sinc)[0] == traces(g, dense, Interpolation::Linear)[0],
              "dense samples are joined with lines");
        g.settings.peak_detect = true;
        check(traces(g, w, Interpolation::Sinc)[0] == linear, "no sinc on peak detect pairs");
    }

    // Inverted channel: mirrored about its 0 V code (level 100).
    {
        h6xx4::Frame g;
        g.settings.depth = 4;
        g.settings.trigger_position = 50;
        g.settings.level[1] = 100;
        g.codes[1] = {130, 130, 130, 130};
        ScreenWindow w{1, 0.5, false};
        auto plain = traces(g, w)[1];
        w.invert[1] = true;
        auto inverted = traces(g, w)[1];
        check(near(plain[1], (130 - 128) / 31.0) && near(inverted[1], (70 - 128) / 31.0), "inverted trace mirrored");
    }

    std::printf("trace tests: %d failures\n", failures);
    return failures ? 1 : 0;
}
