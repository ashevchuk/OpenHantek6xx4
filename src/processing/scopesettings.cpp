// SPDX-License-Identifier: GPL-3.0-or-later

#include "scopesettings.h"

#include <algorithm>
#include <cmath>

namespace processing {

uint8_t ScopeSettings::mask() const
{
    uint8_t m = 0;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        if (channels[ch].enabled)
            m |= static_cast<uint8_t>(1 << ch);
    return m;
}

bool ScopeSettings::roll() const
{
    return sample_rate <= 0 && timebase >= h6xx4::FIRST_ROLL_TIMEBASE;
}

double ScopeSettings::timebase_seconds() const
{
    const auto &tb = h6xx4::timebases[timebase];
    return static_cast<double>(tb[0]) / static_cast<double>(tb[1]);
}

h6xx4::Settings ScopeSettings::to_device() const
{
    h6xx4::Settings s;
    s.mask = mask();
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        const auto &c = channels[ch];
        s.vdiv[ch] = static_cast<uint8_t>(c.vdiv);
        s.coupling[ch] = c.coupling;
        s.level[ch] = static_cast<uint8_t>(std::clamp(c.zero_code, 0, 255));
        s.bandwidth_limit[ch] = c.bandwidth_limit;
    }
    s.timebase = static_cast<uint8_t>(timebase);
    s.auto_sweep = sweep == Sweep::Auto;
    s.slope = trigger_falling ? 1 : 0;
    if (trigger_type == TriggerType::PulseWidth) {
        double ns = std::round(pulse_width * 1e9);
        s.pulse_width_ns = static_cast<uint64_t>(std::clamp(ns, double(h6xx4::PULSE_TICK_NS), double(h6xx4::PULSE_MAX_NS)));
        s.pulse_condition = pulse_condition;
        s.pulse_positive = pulse_positive;
    }
    s.trigger_source = static_cast<uint8_t>(trigger_source);
    const auto &src = channels[trigger_source];
    double code = s.level[trigger_source]
                  + trigger_volts / h6xx4::volts_per_code(static_cast<unsigned>(src.vdiv), static_cast<float>(src.probe));
    s.trigger_level = static_cast<uint8_t>(std::clamp(std::lround(code), 0L, 255L));
    s.trigger_position = static_cast<uint8_t>(std::clamp(trigger_position, 0, 100));
    uint32_t limit = h6xx4::max_depth(s.mask);
    s.depth = std::max<uint32_t>(h6xx4::DEPTH_STEP, std::min(record_length, limit) / h6xx4::DEPTH_STEP * h6xx4::DEPTH_STEP);
    s.roll = roll();
    s.peak_detect = peak_detect;
    s.divider = sample_rate > 0 ? h6xx4::divider_for_rate(sample_rate) : 0;
    return s;
}

ScopeSettings ScopeSettings::with_display(const ScopeSettings &display) const
{
    ScopeSettings s = *this;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        s.channels[ch].invert = display.channels[ch].invert;
    s.view_offset = display.view_offset;
    s.interpolation = display.interpolation;
    s.format = display.format;
    s.xy_x = display.xy_x;
    s.xy_y = display.xy_y;
    s.math = display.math;
    s.decode = display.decode;
    s.spectrum = display.spectrum;
    s.spectrum_zero_divs = display.spectrum_zero_divs;
    s.spectrum_db_per_div = display.spectrum_db_per_div;
    s.spectrum_hz_per_div = display.spectrum_hz_per_div;
    s.window_function = display.window_function;
    return s;
}

bool ScopeSettings::sameDeviceSettings(const ScopeSettings &other) const
{
    const auto a = to_device(), b = other.to_device();
    return a.mask == b.mask && a.vdiv == b.vdiv && a.coupling == b.coupling && a.level == b.level
           && a.timebase == b.timebase && a.auto_sweep == b.auto_sweep && a.slope == b.slope
           && a.trigger_source == b.trigger_source && a.trigger_level == b.trigger_level
           && a.trigger_position == b.trigger_position && a.depth == b.depth && a.roll == b.roll
           && a.peak_detect == b.peak_detect && a.bandwidth_limit == b.bandwidth_limit && a.divider == b.divider
           && a.pulse_width_ns == b.pulse_width_ns && a.pulse_condition == b.pulse_condition
           && a.pulse_positive == b.pulse_positive && sweep == other.sweep;
}

ScreenWindow ScopeSettings::window(double capture_rate) const
{
    ScreenWindow w;
    w.roll = roll();
    w.trigger_fraction = std::clamp(trigger_position, 0, 100) / 100.0;
    w.offset_divs = w.roll ? 0 : view_offset;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        w.invert[ch] = channels[ch].invert;
    if (sample_rate > 0)
        w.samples_per_div = to_device().depth / DIVS_TIME;
    else
        w.samples_per_div = capture_rate * timebase_seconds();
    return w;
}

double ScopeSettings::signed_probe(int channel) const
{
    return channels[channel].invert ? -channels[channel].probe : channels[channel].probe;
}

const char *displayFormatName(DisplayFormat f)
{
    static const char *const names[DISPLAY_FORMAT_COUNT] = {"yt", "xy", "xyDots"};
    return names[static_cast<int>(f)];
}

std::pair<int, int> ScopeSettings::xy_channels() const
{
    if (!channels[xy_x].enabled || !channels[xy_y].enabled)
        return {-1, -1};
    return {xy_x, xy_y};
}

std::vector<double> ScopeSettings::math_values(const h6xx4::Frame &frame) const
{
    if (!math.enabled || frame.codes[math.source_a].empty() || frame.codes[math.source_b].empty())
        return {};
    return mathValues(volts(frame, math.source_a, signed_probe(math.source_a)),
                      volts(frame, math.source_b, signed_probe(math.source_b)), math.operation);
}

double ScopeSettings::volts_per_div(int channel) const
{
    const auto &v = h6xx4::vdivs[channels[channel].vdiv];
    return static_cast<double>(v[0]) / static_cast<double>(v[1]) * channels[channel].probe;
}

double ScopeSettings::zero_divs(int channel) const
{
    return (channels[channel].zero_code - h6xx4::SCREEN_CENTER_CODE) / double(h6xx4::CODES_PER_DIV);
}

void ScopeSettings::set_zero_divs(int channel, double divs)
{
    long code = std::lround(h6xx4::SCREEN_CENTER_CODE + divs * h6xx4::CODES_PER_DIV);
    channels[channel].zero_code = static_cast<int>(std::clamp(code, 0L, 255L));
}

double ScopeSettings::trigger_divs() const
{
    return (to_device().trigger_level - h6xx4::SCREEN_CENTER_CODE) / double(h6xx4::CODES_PER_DIV);
}

AnalysisInput ScopeSettings::analysis_input(double capture_rate) const
{
    AnalysisInput in;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        in.probe[ch] = signed_probe(ch);
    in.window = window_function;
    in.screen = this->window(capture_rate);
    return in;
}

void ScopeSettings::set_trigger_divs(double divs)
{
    trigger_volts = (divs - zero_divs(trigger_source)) * volts_per_div(trigger_source);
}

} // namespace processing
