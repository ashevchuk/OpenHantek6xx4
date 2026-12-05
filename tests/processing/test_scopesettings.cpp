// SPDX-License-Identifier: GPL-3.0-or-later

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

} // namespace

int main()
{
    ScopeSettings s;
    s.channels[3] = {true, 5, h6xx4::DC, 10, 64, false}; // CH4 100 mV/div at the input, x10
    s.trigger_source = 3;
    s.trigger_volts = 1.0;
    auto d = s.to_device();
    // 1 V at the tip = 0.1 V at the input = 31 codes per 100 mV div -> 64 + 31
    check(d.trigger_level == 95, "trigger code from volts, probe and zero code: " + std::to_string(d.trigger_level));
    check(d.mask == 0b1001, "mask");
    check(d.auto_sweep && !d.roll && d.divider == 0, "auto sweep, no roll, timebase rate");

    s.trigger_volts = 100;
    check(s.to_device().trigger_level == 255, "trigger level clamped high");
    s.trigger_volts = -100;
    check(s.to_device().trigger_level == 0, "trigger level clamped low");

    s.record_length = 65024;
    check(s.to_device().depth == 32256, "record length clamped for two channels");
    s.channels[0].enabled = false;
    check(s.to_device().depth == 65024, "full length for one channel");
    s.record_length = 5000;
    check(s.to_device().depth == 4608, "record length rounded down to whole packets");

    s.timebase = h6xx4::FIRST_ROLL_TIMEBASE;
    check(s.roll() && s.to_device().roll, "roll from 500 ms/div");
    s.sample_rate = 1e6;
    check(!s.roll() && s.to_device().divider == 125, "explicit sample rate disables roll");

    ScopeSettings w;
    w.timebase = 17; // 1 ms/div
    auto win = w.window(250000);
    check(std::fabs(win.samples_per_div - 250) < 1e-9 && std::fabs(win.trigger_fraction - 0.5) < 1e-9,
          "window from timebase");
    w.sample_rate = 1e6;
    check(std::fabs(w.window(1e6).samples_per_div - 409.6) < 1e-9, "explicit rate fills the screen with the record");

    ScopeSettings v;
    v.channels[3] = {true, 5, h6xx4::DC, 10, 64, false};
    v.trigger_source = 3;
    check(std::fabs(v.volts_per_div(3) - 1.0) < 1e-12, "100 mV/div at the input with x10 is 1 V/div at the tip");
    check(std::fabs(v.zero_divs(3) - (64 - 128) / 31.0) < 1e-12, "zero position in divisions");
    v.set_zero_divs(3, 1.0);
    check(v.channels[3].zero_code == 159, "zero position set from divisions: " + std::to_string(v.channels[3].zero_code));
    v.set_zero_divs(3, 10);
    check(v.channels[3].zero_code == 255, "zero position clamped");
    v.channels[3].zero_code = 64;
    v.set_trigger_divs(v.zero_divs(3) + 1.0); // one division above 0 V at 1 V/div
    check(std::fabs(v.trigger_volts - 1.0) < 1e-9, "trigger volts from screen position");
    check(v.to_device().trigger_level == 95, "and back to the same screen code");
    check(std::fabs(v.trigger_divs() - (95 - 128) / 31.0) < 1e-12, "trigger position as the device places it");

    // Pulse-width trigger: seconds to nanoseconds; edge trigger: no width.
    {
        ScopeSettings p;
        check(p.to_device().pulse_width_ns == 0, "edge trigger has no pulse width");
        p.trigger_type = TriggerType::PulseWidth;
        p.pulse_width = 0.1;
        p.pulse_condition = h6xx4::PULSE_LONGER;
        p.pulse_positive = false;
        auto d = p.to_device();
        check(d.pulse_width_ns == 100'000'000 && d.pulse_condition == h6xx4::PULSE_LONGER && !d.pulse_positive,
              "pulse width, condition and polarity");
        p.pulse_width = 1e-12;
        check(p.to_device().pulse_width_ns == h6xx4::PULSE_TICK_NS, "pulse width at least one tick");
        p.pulse_width = 1e3;
        check(p.to_device().pulse_width_ns == h6xx4::PULSE_MAX_NS, "pulse width at most the 32-bit bound");
    }

    // The view offset and spectrum settings do not change the device settings.
    {
        ScopeSettings a, b;
        b.view_offset = 3;
        b.spectrum[0] = true;
        b.spectrum_hz_per_div = 1000;
        check(a.sameDeviceSettings(b), "display settings leave the device settings alone");
        check(std::fabs(b.window(1e6).offset_divs - 3) < 1e-12, "window carries the view offset");
        b.channels[0].vdiv = 3;
        check(!a.sameDeviceSettings(b), "V/div changes the device settings");
        ScopeSettings c;
        c.timebase = 26; // roll
        c.view_offset = 3;
        check(c.window(1e3).offset_divs == 0, "roll has no view offset");
    }

    // Inversion: a display setting, the probe factor's sign.
    {
        ScopeSettings a, b;
        b.channels[0].probe = 10;
        b.channels[0].invert = true;
        check(b.signed_probe(0) == -10 && b.analysis_input(1e6).probe[0] == -10, "inverted probe factor");
        check(b.window(1e6).invert[0] && !b.window(1e6).invert[1], "window marks inverted channels");
        a.channels[0].probe = 10;
        check(a.sameDeviceSettings(b), "inversion leaves the device settings alone");
    }

    // X-Y of the chosen channels, while both are on.
    {
        ScopeSettings xy;
        xy.xy_x = 3;
        xy.xy_y = 0;
        check(xy.xy_channels() == std::pair{-1, -1}, "x-y needs both chosen channels on");
        xy.channels[3].enabled = true;
        check(xy.xy_channels() == std::pair{3, 0}, "x = CH4, y = CH1");
        xy.channels[0].enabled = false;
        check(xy.xy_channels() == std::pair{-1, -1}, "no x-y while the y channel is off");
    }

    // A captured frame shown with the display settings of now.
    {
        ScopeSettings captured, now;
        captured.channels[0].vdiv = 3;
        captured.timebase = 12;
        now.channels[0].vdiv = 9;
        now.channels[0].invert = true;
        now.timebase = 20;
        now.view_offset = 2.5;
        now.interpolation = Interpolation::Step;
        now.format = DisplayFormat::XYLines;
        now.xy_x = 3;
        now.xy_y = 2;
        now.math.enabled = true;
        now.spectrum[MATH_TRACE] = true;
        now.spectrum_zero_divs[1] = -1;
        now.spectrum_db_per_div = 5;
        now.spectrum_hz_per_div = 100;
        now.window_function = WindowFunction::Hann;
        now.decode.protocol = "spi";
        now.decode.threshold[2] = 3.0;
        auto s = captured.with_display(now);
        check(s.channels[0].vdiv == 3 && s.timebase == 12, "the device settings stay those of the capture");
        check(s.channels[0].invert && s.view_offset == 2.5 && s.interpolation == Interpolation::Step
                  && s.format == DisplayFormat::XYLines && s.xy_x == 3 && s.xy_y == 2 && s.math == now.math
                  && s.spectrum == now.spectrum && s.spectrum_zero_divs == now.spectrum_zero_divs
                  && s.spectrum_db_per_div == 5 && s.spectrum_hz_per_div == 100
                  && s.window_function == WindowFunction::Hann && s.decode == now.decode,
              "the display settings are those of now");
    }

    std::printf("scope settings tests: %d failures\n", failures);
    return failures ? 1 : 0;
}
