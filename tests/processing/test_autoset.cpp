// SPDX-License-Identifier: GPL-3.0-or-later
//
// Autoset against a simulated device: frames are made from signal
// functions with the capture settings autoset asks for, as the device
// would deliver them (rate and record length from the settings, codes
// from the V/div and 0 V position, peak detect as max/min pairs, noise).

#include "processing/autoset.h"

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

using Signal = std::function<double(double)>; // volts at the probe tip over time
using Signals = std::array<Signal, h6xx4::CHANNELS>;

constexpr int PEAK_SUBSAMPLES = 16;

class SimulatedDevice {
public:
    explicit SimulatedDevice(Signals signals) : signals_(std::move(signals)) {}

    h6xx4::Frame capture(const ScopeSettings &s)
    {
        auto d = s.to_device();
        h6xx4::Frame f;
        f.settings = d;
        f.sample_rate = h6xx4::capture_rate(d);
        const double dt = 1 / f.sample_rate;
        for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
            if (!(d.mask & (1 << ch)))
                continue;
            const auto &sig = signals_[ch];
            const double vpc = h6xx4::volts_per_code(d.vdiv[ch], float(s.channels[ch].probe));
            auto code = [&](double v) {
                long c = std::lround(d.level[ch] + v / vpc + noise());
                return uint8_t(std::clamp(c, 0L, 255L));
            };
            auto &codes = f.codes[ch];
            codes.resize(d.depth);
            for (uint32_t i = 0; i < d.depth; i++) {
                if (d.peak_detect) {
                    // Each pair holds the maximum and minimum of two sample periods.
                    uint32_t pair = i / 2;
                    double lo = 1e300, hi = -1e300;
                    for (int k = 0; k < PEAK_SUBSAMPLES; k++) {
                        double v = sig(t0_ + (2 * pair + 2.0 * k / PEAK_SUBSAMPLES) * dt);
                        lo = std::min(lo, v);
                        hi = std::max(hi, v);
                    }
                    codes[i] = code(i % 2 ? lo : hi);
                } else {
                    codes[i] = code(sig(t0_ + i * dt));
                }
            }
        }
        // Captures start at unrelated times.
        t0_ += d.depth * dt + 0.3719;
        captures++;
        return f;
    }

    int captures = 0;

private:
    // Uniform noise of +-1 code, deterministic.
    double noise()
    {
        seed_ = seed_ * 1103515245u + 12345u;
        return ((seed_ >> 16) % 2001) / 1000.0 - 1.0;
    }

    Signals signals_;
    double t0_ = 0.0123;
    uint32_t seed_ = 1;
};

constexpr int MAX_CAPTURES = 40;

Autoset run(const ScopeSettings &user, const Signals &signals, int *captures = nullptr)
{
    SimulatedDevice device(signals);
    Autoset a(user);
    while (!a.finished() && device.captures < MAX_CAPTURES)
        a.next(device.capture(a.captureSettings()));
    check(a.finished(), "autoset finishes");
    if (captures)
        *captures = device.captures;
    return a;
}

Signal square(double freq, double low, double high, double duty = 0.5)
{
    return [=](double t) { return std::fmod(t * freq, 1.0) < duty ? high : low; };
}

Signal flat(double v)
{
    return [=](double) { return v; };
}

ScopeSettings oneChannel(int ch, int vdiv, double probe)
{
    ScopeSettings s;
    for (auto &c : s.channels)
        c.enabled = false;
    s.channels[ch] = {true, vdiv, h6xx4::DC, probe, h6xx4::SCREEN_CENTER_CODE, false};
    s.trigger_source = ch;
    return s;
}

// Indices into h6xx4::vdivs and h6xx4::timebases.
constexpr int VDIV_50MV = 4, VDIV_100MV = 5, VDIV_500MV = 7, VDIV_1V = 8, VDIV_10V = 11;
constexpr int TB_5US = 10, TB_20US = 12, TB_200US = 15, TB_1MS = 17, TB_200MS = 24;

} // namespace

int main()
{
    // 1 kHz compensation square 0..2 V through a x10 probe, starting at the
    // least sensitive range: 0.5 V/div at the tip (4 div), 0 V two
    // divisions below the centre, 200 us/div (2 periods), trigger at 1 V.
    {
        auto user = oneChannel(0, VDIV_10V, 10);
        user.sweep = Sweep::Single;
        user.record_length = 15872;
        int captures = 0;
        auto a = run(user, {square(1000, 0, 2), {}, {}, {}}, &captures);
        const auto &r = a.result();
        check(a.outcome() == AutosetOutcome::Done, "1 kHz: done");
        check(r.channels[0].vdiv == VDIV_50MV, "1 kHz: 50 mV/div at the input, got " + std::to_string(r.channels[0].vdiv));
        near(r.zero_divs(0), -2, 0.05, "1 kHz: 0 V two divisions down");
        check(r.timebase == TB_200US, "1 kHz: 200 us/div, got " + std::to_string(r.timebase));
        near(r.trigger_volts, 1.0, 0.1, "1 kHz: trigger mid-swing");
        check(!r.trigger_falling, "1 kHz: rising slope");
        check(r.sweep == Sweep::Auto, "single sweep becomes auto");
        check(r.record_length == 15872 && !r.peak_detect, "record length and peak detect kept");
        check(captures <= 10, "1 kHz: few captures: " + std::to_string(captures));
    }

    // 50 kHz sine of 0.25 Vpp, x1 probe, starting at the most sensitive
    // range (clipped): 50 mV/div (5 div), 5 us/div (2.5 periods).
    {
        auto user = oneChannel(1, 0, 1);
        auto a = run(user, Signals{Signal{}, [](double t) { return 0.125 * std::sin(2 * PI * 50e3 * t); }, Signal{}, Signal{}});
        const auto &r = a.result();
        check(a.outcome() == AutosetOutcome::Done, "50 kHz: done");
        check(r.channels[1].vdiv == VDIV_50MV, "50 kHz: 50 mV/div, got " + std::to_string(r.channels[1].vdiv));
        near(r.zero_divs(1), 0, 0.05, "50 kHz: 0 V at the centre");
        check(r.timebase == TB_5US, "50 kHz: 5 us/div, got " + std::to_string(r.timebase));
        near(r.trigger_volts, 0, 0.02, "50 kHz: trigger at 0 V");
    }

    // GPS PPS: 1 Hz, 100 ms pulses of 3.5 V, x10 probe: 1 V/div at the tip
    // (3.5 div), 200 ms/div (2 periods), trigger at 1.75 V.
    {
        auto user = oneChannel(0, VDIV_10V, 10);
        int captures = 0;
        auto a = run(user, {square(1, 0, 3.5, 0.1), {}, {}, {}}, &captures);
        const auto &r = a.result();
        check(a.outcome() == AutosetOutcome::Done, "PPS: done");
        check(r.channels[0].vdiv == VDIV_100MV, "PPS: 100 mV/div, got " + std::to_string(r.channels[0].vdiv));
        near(r.zero_divs(0), -1.75, 0.05, "PPS: signal centred");
        check(r.timebase == TB_200MS, "PPS: 200 ms/div, got " + std::to_string(r.timebase));
        near(r.trigger_volts, 1.75, 0.2, "PPS: trigger mid-swing");
        // The fast window shows the pulse in some captures only, which
        // switches to the slow phase at once; one slow capture settles it.
        check(captures <= 7, "PPS: few captures: " + std::to_string(captures));
    }

    // A channel without a signal keeps its settings; the trigger moves from
    // it to the channel with the signal.
    {
        auto user = oneChannel(0, VDIV_10V, 10);
        user.channels[2] = {true, VDIV_500MV, h6xx4::DC, 1, 100, false};
        user.trigger_source = 2;
        auto a = run(user, {square(1000, 0, 2), {}, flat(0), {}});
        const auto &r = a.result();
        check(a.outcome() == AutosetOutcome::Done, "two channels: done");
        check(r.channels[2].vdiv == VDIV_500MV && r.channels[2].zero_code == 100, "flat channel keeps its settings");
        check(r.trigger_source == 0, "trigger moves to the channel with the signal");
        check(r.channels[0].vdiv == VDIV_50MV && r.timebase == TB_200US, "signal channel set");
    }

    // No signal at all: nothing changes.
    {
        auto user = oneChannel(3, VDIV_1V, 1);
        user.timebase = TB_1MS;
        user.channels[3].zero_code = 90;
        auto a = run(user, Signals{Signal{}, Signal{}, Signal{}, flat(0)});
        const auto &r = a.result();
        check(a.outcome() == AutosetOutcome::NoSignal, "no signal: outcome");
        check(r.channels[3].vdiv == VDIV_1V && r.channels[3].zero_code == 90 && r.timebase == TB_1MS,
              "no signal: settings unchanged");
    }

    // A DC level has no swing: it counts as no signal, nothing changes.
    {
        auto user = oneChannel(0, VDIV_10V, 1);
        user.timebase = TB_1MS;
        auto a = run(user, {flat(3.0), {}, {}, {}});
        const auto &r = a.result();
        check(a.outcome() == AutosetOutcome::NoSignal, "DC level: no signal (no swing)");
        check(r.timebase == TB_1MS, "DC level: timebase unchanged");
    }

    // 10 kHz sine of 0.4 Vpp on 5 V: 0 V can only go 4.1 div below the
    // centre, so 1 V/div holds the signal on screen; 20 us/div.
    {
        auto user = oneChannel(0, VDIV_10V, 1);
        auto a = run(user, {[](double t) { return 5 + 0.2 * std::sin(2 * PI * 10e3 * t); }, {}, {}, {}});
        const auto &r = a.result();
        check(a.outcome() == AutosetOutcome::Done, "offset sine: done");
        check(r.channels[0].vdiv == VDIV_1V, "offset sine: 1 V/div, got " + std::to_string(r.channels[0].vdiv));
        double top = 5.2 / r.volts_per_div(0) + r.zero_divs(0), bottom = 4.8 / r.volts_per_div(0) + r.zero_divs(0);
        check(top <= 4 && bottom >= -4, "offset sine on screen");
        check(r.timebase == TB_20US, "offset sine: 20 us/div, got " + std::to_string(r.timebase));
        near(r.trigger_volts, 5, 0.1, "offset sine: trigger at the mean");
    }

    // No channel enabled: finished at once, unchanged.
    {
        ScopeSettings user = oneChannel(0, VDIV_1V, 1);
        user.channels[0].enabled = false;
        Autoset a(user);
        check(a.finished() && a.outcome() == AutosetOutcome::NoSignal, "no channel: finished at once");
    }

    if (failures == 0)
        std::printf("ok\n");
    return failures ? 1 : 0;
}
