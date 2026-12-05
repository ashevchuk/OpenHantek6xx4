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

ScreenWindow ScopeSettings::window(double capture_rate) const
{
    ScreenWindow w;
    w.roll = roll();
    w.trigger_fraction = std::clamp(trigger_position, 0, 100) / 100.0;
    if (sample_rate > 0)
        w.samples_per_div = to_device().depth / DIVS_TIME;
    else
        w.samples_per_div = capture_rate * timebase_seconds();
    return w;
}

} // namespace processing
