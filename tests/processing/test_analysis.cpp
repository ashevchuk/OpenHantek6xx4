// SPDX-License-Identifier: GPL-3.0-or-later
//
// Measurements on synthetic frames: signals quantised to screen codes the
// way the device delivers them.

#include "processing/analysis.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

using namespace processing;

namespace {

int failures = 0;
constexpr double PI = 3.14159265358979323846;

void check(bool ok, const std::string &what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        failures++;
    }
}

void near(double got, double want, double tolerance, const std::string &what)
{
    check(std::fabs(got - want) <= tolerance,
          what + ": " + std::to_string(got) + ", expected " + std::to_string(want) + " +- " + std::to_string(tolerance));
}

// CH1 at 100 mV/div at the input with a x10 probe (1 V/div at the tip,
// 31 codes per division), zero at code 128.
h6xx4::Frame frame(double rate, uint32_t n, const std::function<double(double)> &signal)
{
    h6xx4::Frame f;
    f.sample_rate = rate;
    f.settings.mask = 1;
    f.settings.vdiv[0] = 5;
    f.settings.level[0] = 128;
    f.settings.depth = n;
    f.settings.trigger_position = 50;
    f.codes[0].resize(n);
    double perCode = h6xx4::volts_per_code(5, 10);
    for (uint32_t i = 0; i < n; i++) {
        long code = std::lround(128 + signal(i / rate) / perCode);
        f.codes[0][i] = uint8_t(std::clamp(code, 0L, 255L));
    }
    return f;
}

AnalysisInput input(double rate, uint32_t n)
{
    AnalysisInput in;
    in.probe = {10, 1, 1, 1};
    in.screen = {n / 10.0, 0.5, false}; // whole record on screen
    (void)rate;
    return in;
}

} // namespace

int main()
{
    Analyzer analyzer;
    const double rate = 1e6;
    const uint32_t n = 16384;
    const double lsb = h6xx4::volts_per_code(5, 10); // ~32 mV

    // Sine, 1 kHz, 1 V amplitude, 0.5 V offset.
    auto sine = frame(rate, n, [](double t) { return 0.5 + std::sin(2 * PI * 1000 * t); });
    auto m = analyzer.analyze(sine, input(rate, n))[0];
    check(m.valid && !m.clipped, "sine valid, not clipped");
    near(m.vpp, 2.0, 2 * lsb, "sine Vpp");
    near(m.dc, 0.5, lsb, "sine DC");
    near(m.ac, 1 / std::sqrt(2.0), lsb, "sine AC rms");
    near(m.rms, std::sqrt(0.25 + 0.5), lsb, "sine rms");
    near(m.frequency, 1000, 1000 * 0.001, "sine frequency");
    near(m.period, 1e-3, 1e-6, "sine period");
    check(m.thd < 0.05, "sine THD small: " + std::to_string(m.thd));
    near(m.duty, 0.5, 0.01, "sine duty");
    double peak = *std::max_element(m.spectrum.begin(), m.spectrum.end());
    near(peak, 20 * std::log10(1 / std::sqrt(2.0)), 1.5, "sine spectrum peak at its rms level in dBV");
    near(m.spectrum_interval, rate / n, 1e-9, "spectrum bin width");
    check(!analyzer.analyze(sine, input(rate, n))[1].valid, "disabled channel not measured");

    // Square, 2 kHz, 25 % duty, 0..2 V.
    auto square = frame(rate, n, [](double t) { return std::fmod(t * 2000, 1.0) < 0.25 ? 2.0 : 0.0; });
    m = analyzer.analyze(square, input(rate, n))[0];
    near(m.frequency, 2000, 2, "square frequency");
    near(m.duty, 0.25, 0.005, "square duty");
    near(m.pulse_positive, 125e-6, 2e-6, "square positive width");
    near(m.pulse_negative, 375e-6, 2e-6, "square negative width");
    near(m.dc, 0.5, lsb, "square DC");
    near(m.vmin, 0, lsb, "square min");
    near(m.vmax, 2, lsb, "square max");
    // Odd harmonics of a 25 % square: THD well above zero.
    check(m.thd > 0.3, "square THD: " + std::to_string(m.thd));

    for (auto w = 0; w < WINDOW_FUNCTION_COUNT; w++) {
        AnalysisInput in = input(rate, n);
        in.window = WindowFunction(w);
        auto mw = analyzer.analyze(square, in)[0];
        near(mw.frequency, 2000, 2, std::string("square frequency with window ") + windowFunctionName(WindowFunction(w)));
    }

    // Few periods in the record: 1 kHz square at 1.25 MSa/s in 4096 samples
    // (3.3 periods, 305 Hz per spectrum bin), as at 200 us/div.
    const double shortRate = 1.25e6;
    auto shortSquare = frame(shortRate, 4096, [](double t) { return std::fmod(t * 1000 + 0.3, 1.0) < 0.5 ? 2.0 : 0.0; });
    m = analyzer.analyze(shortSquare, input(shortRate, 4096))[0];
    near(m.frequency, 1000, 1000 * 0.001, "square frequency, 3.3 periods");
    near(m.period, 1e-3, 1e-6, "square period, 3.3 periods");
    auto shortSine = frame(shortRate, 4096, [](double t) { return std::sin(2 * PI * 1000 * t + 1); });
    m = analyzer.analyze(shortSine, input(shortRate, 4096))[0];
    near(m.frequency, 1000, 1000 * 0.001, "sine frequency, 3.3 periods");

    // DC only: no frequency, no pulses.
    auto dc = frame(rate, n, [](double) { return 1.0; });
    m = analyzer.analyze(dc, input(rate, n))[0];
    near(m.dc, 1.0, lsb, "DC level");
    near(m.vpp, 0, 1e-12, "DC Vpp");
    check(std::isnan(m.duty) && std::isnan(m.pulse_positive), "DC has no pulses");

    // Clipping.
    auto clipped = frame(rate, n, [](double t) { return 10 * std::sin(2 * PI * 1000 * t); });
    check(analyzer.analyze(clipped, input(rate, n))[0].clipped, "clipped signal flagged");

    // Vmin/Vmax only of the part on screen: a step after the screen.
    auto step = frame(rate, 4096, [](double t) { return t > 3500e-6 ? 2.0 : 0.0; });
    AnalysisInput in = input(rate, 4096);
    in.screen = {250, 0.5, false}; // samples ~798 .. 3298 on screen
    m = analyzer.analyze(step, in)[0];
    near(m.vmax, 0, lsb, "Vmax of the screen part ignores samples off screen");

    // Spectrum trace: full span over the width, 0 dBV at the top.
    auto t = spectrumTrace(m, 20, 0);
    check(t.size() == 2 * m.spectrum.size(), "spectrum trace has a point per bin");
    near(t[0], -5, 1e-6, "spectrum starts at the left edge");
    near(t[t.size() - 2], 5, 1e-4, "spectrum ends at the right edge");
    // 1 kHz/div: the bin of 2 kHz lies 2 divisions right of the left edge.
    auto zoomed = spectrumTrace(m, 20, 1000);
    double binsPer2k = 2000 / m.spectrum_interval;
    near(zoomed[2 * size_t(std::lround(binsPer2k))], -5 + std::lround(binsPer2k) * m.spectrum_interval / 1000, 1e-4,
         "spectrum x scale in Hz per division");
    check(zoomed.size() / 2 <= size_t(10000 / m.spectrum_interval) + 2, "zoomed spectrum stops after the right edge");

    std::printf("analysis tests: %d failures\n", failures);
    return failures ? 1 : 0;
}
