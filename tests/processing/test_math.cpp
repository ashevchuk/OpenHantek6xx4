// SPDX-License-Identifier: GPL-3.0-or-later
//
// The math channel: the operations, its values from a frame's channels,
// its trace and its measurements.

#include "processing/scopesettings.h"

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
    return std::fabs(a - b) < 1e-6;
}

// CH1 and CH2 at 100 mV/div at the input, zero at code 128; CH1 a ramp of
// codes, CH2 a constant code 160 (one division above zero).
h6xx4::Frame twoChannels(uint32_t n)
{
    h6xx4::Frame f;
    f.sample_rate = 1e6;
    f.settings.mask = 0b11;
    f.settings.depth = n;
    f.settings.trigger_position = 50;
    for (int ch : {0, 1}) {
        f.settings.vdiv[ch] = 5;
        f.settings.level[ch] = 128;
        f.codes[ch].resize(n);
        for (uint32_t i = 0; i < n; i++)
            f.codes[ch][i] = ch == 0 ? uint8_t(64 + i % 128) : uint8_t(160);
    }
    return f;
}

} // namespace

int main()
{
    // The operations, over the shorter input.
    {
        const std::vector<double> a = {1, 2, -3, 4}, b = {2, 0.5, 2};
        auto add = mathValues(a, b, MathOperation::Add);
        auto sub = mathValues(a, b, MathOperation::Subtract);
        auto mul = mathValues(a, b, MathOperation::Multiply);
        auto div = mathValues(a, b, MathOperation::Divide);
        check(add.size() == 3 && near(add[0], 3) && near(add[1], 2.5) && near(add[2], -1), "add");
        check(sub.size() == 3 && near(sub[0], -1) && near(sub[1], 1.5) && near(sub[2], -5), "subtract");
        check(mul.size() == 3 && near(mul[0], 2) && near(mul[1], 1) && near(mul[2], -6), "multiply");
        check(div.size() == 3 && near(div[0], 0.5) && near(div[1], 4) && near(div[2], -1.5), "divide");
        auto zero = mathValues({1, 3, 5, 7}, {0, 1, 0, 2}, MathOperation::Divide);
        check(near(zero[0], 0) && near(zero[1], 3) && near(zero[2], 3) && near(zero[3], 3.5),
              "a quotient by 0 repeats the previous one, 0 at the start");
        check(std::string(mathUnit(MathOperation::Multiply)) == "V²" && std::string(mathUnit(MathOperation::Divide)).empty(),
              "units");
        const auto &scales = mathScales();
        check(scales.size() == 19 && near(scales.front(), 1e-3) && near(scales[1], 2e-3) && near(scales.back(), 1e3),
              "scales 1 m .. 1 k in 1-2-5 steps");
    }

    // Values from a frame: volts at the probe tips, inversion included.
    {
        auto f = twoChannels(512);
        ScopeSettings s;
        s.channels[0] = {true, 5, h6xx4::DC, 10};
        s.channels[1] = {true, 5, h6xx4::DC, 1};
        s.math = {true, 0, 1, MathOperation::Subtract, 1, 0};
        auto a = volts(f, 0, 10), b = volts(f, 1, 1);
        auto m = s.math_values(f);
        bool same = m.size() == 512;
        for (size_t i = 0; same && i < m.size(); i++)
            same = near(m[i], a[i] - b[i]);
        check(same, "CH1 - CH2 in volts at the probe tips");
        check(near(b[0], h6xx4::volts_per_code(5, 1) * 32), "CH2 is 32 codes above zero");

        s.channels[1].invert = true;
        m = s.math_values(f);
        check(near(m[7], a[7] + b[7]), "an inverted source enters with its sign");

        s.math.enabled = false;
        check(s.math_values(f).empty(), "off: no values");
        s.math.enabled = true;
        s.math.source_b = 2;
        check(s.math_values(f).empty(), "a source without samples: no values");
    }

    // The trace: the channels' x placement, y = value / scale + position.
    {
        auto f = twoChannels(4096);
        ScreenWindow w{250, 0.5, false};
        std::vector<double> values(4096, 2.0);
        auto t = valueTrace(f, values, 0.5, 1.0, w, Interpolation::Linear);
        auto channel = traces(f, w, Interpolation::Linear)[0];
        check(t.size() == channel.size() && !t.empty(), "as many points as a channel's trace");
        bool placed = true;
        for (size_t k = 0; placed && k < t.size(); k += 2)
            placed = near(t[k], channel[k]) && near(t[k + 1], 5.0);
        check(placed, "same x as the channels, y = 2 / 0.5 + 1");
        values[2048] = 4.0;
        auto sinc = valueTrace(f, values, 1.0, 0.0, {2, 0.5, false}, Interpolation::Sinc);
        check(sinc.size() > 2 * 12, "sin(x)/x adds points between sparse samples");
    }

    // Measurements of the values.
    {
        auto f = twoChannels(4096);
        AnalysisInput in;
        in.screen = {409.6, 0.5, false};
        std::vector<double> values(4096);
        for (size_t i = 0; i < values.size(); i++)
            values[i] = (i / 256) % 2 ? 3.0 : -1.0; // 4096 / 512 = 8 periods
        Analyzer analyzer;
        auto m = analyzer.analyzeValues(f, values, in);
        check(m.valid && near(m.vmax, 3) && near(m.vmin, -1) && near(m.vpp, 4) && near(m.dc, 1), "levels");
        check(std::fabs(m.frequency - 1e6 / 512) < 1, "frequency " + std::to_string(m.frequency));
    }

    if (failures)
        std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
