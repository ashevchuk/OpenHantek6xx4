// SPDX-License-Identifier: GPL-3.0-or-later

#include "traces.h"

#include <cmath>

namespace processing {

long trigger_index(uint32_t depth, uint8_t trigger_position)
{
    return static_cast<long>(depth) * trigger_position / 100;
}

std::array<Trace, h6xx4::CHANNELS> traces(const h6xx4::Frame &frame, const ScreenWindow &window)
{
    std::array<Trace, h6xx4::CHANNELS> out;
    const double half = DIVS_TIME / 2;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        const auto &codes = frame.codes[ch];
        if (codes.empty())
            continue;
        const long n = static_cast<long>(codes.size());
        // x of sample 0 and the x step per sample
        double x0;
        if (window.roll)
            x0 = half - (n - 1) / window.samples_per_div;
        else
            x0 = -half + DIVS_TIME * window.trigger_fraction
                 - trigger_index(frame.settings.depth, frame.settings.trigger_position) / window.samples_per_div;
        const double dx = 1.0 / window.samples_per_div;
        long first = std::max(0L, static_cast<long>(std::ceil((-half - x0) / dx)) - 1);
        long last = std::min(n - 1, static_cast<long>(std::floor((half - x0) / dx)) + 1);
        Trace &t = out[ch];
        if (first > last)
            continue;
        t.reserve(2 * static_cast<size_t>(last - first + 1));
        for (long i = first; i <= last; i++) {
            t.push_back(static_cast<float>(x0 + i * dx));
            t.push_back((codes[i] - h6xx4::SCREEN_CENTER_CODE) / h6xx4::CODES_PER_DIV);
        }
    }
    return out;
}

} // namespace processing
