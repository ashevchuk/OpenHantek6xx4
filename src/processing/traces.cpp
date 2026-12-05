// SPDX-License-Identifier: GPL-3.0-or-later

#include "traces.h"

#include <algorithm>
#include <cmath>

namespace processing {

long trigger_index(uint32_t depth, uint8_t trigger_position)
{
    return static_cast<long>(depth) * trigger_position / 100;
}

namespace {

// x of sample 0 of a channel, in divisions.
double firstX(const h6xx4::Frame &frame, long n, const ScreenWindow &window)
{
    double offset = window.roll ? 0 : window.offset_divs;
    return recordExtent(n, frame.settings.depth, frame.settings.trigger_position, window).first - offset;
}

} // namespace

RecordExtent recordExtent(long n, uint32_t depth, uint8_t trigger_position, const ScreenWindow &window)
{
    const double half = DIVS_TIME / 2;
    double first = window.roll ? half - (n - 1) / window.samples_per_div
                               : -half + DIVS_TIME * window.trigger_fraction
                                     - trigger_index(depth, trigger_position) / window.samples_per_div;
    return {first, first + (n - 1) / window.samples_per_div};
}

std::pair<double, double> offsetLimits(const RecordExtent &extent)
{
    const double half = DIVS_TIME / 2;
    return {std::min(0.0, extent.first + half), std::max(0.0, extent.last - half)};
}

std::pair<long, long> screenRange(const h6xx4::Frame &frame, int channel, const ScreenWindow &window)
{
    const long n = static_cast<long>(frame.codes[channel].size());
    const double half = DIVS_TIME / 2;
    const double x0 = firstX(frame, n, window);
    const double dx = 1.0 / window.samples_per_div;
    long first = std::max(0L, static_cast<long>(std::ceil((-half - x0) / dx)) - 1);
    long last = std::min(n - 1, static_cast<long>(std::floor((half - x0) / dx)) + 1);
    return {first, last};
}

std::array<Trace, h6xx4::CHANNELS> traces(const h6xx4::Frame &frame, const ScreenWindow &window)
{
    std::array<Trace, h6xx4::CHANNELS> out;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        const auto &codes = frame.codes[ch];
        if (codes.empty())
            continue;
        const double x0 = firstX(frame, static_cast<long>(codes.size()), window);
        const double dx = 1.0 / window.samples_per_div;
        auto [first, last] = screenRange(frame, ch, window);
        if (first > last)
            continue;
        Trace &t = out[ch];
        t.reserve(2 * static_cast<size_t>(last - first + 1));
        for (long i = first; i <= last; i++) {
            t.push_back(static_cast<float>(x0 + i * dx));
            t.push_back((codes[i] - h6xx4::SCREEN_CENTER_CODE) / h6xx4::CODES_PER_DIV);
        }
    }
    return out;
}

} // namespace processing
