// SPDX-License-Identifier: GPL-3.0-or-later

#include "traces.h"

#include <h6xx4/description.h>

#include <algorithm>
#include <cmath>

namespace processing {

long trigger_index(uint32_t depth, uint8_t trigger_position, double sample_rate)
{
    return static_cast<long>(depth) * trigger_position / 100
           - std::lround(h6xx4::HANTEK_6254BD.trigger_latency * sample_rate);
}

namespace {

// x of sample 0 of a channel, in divisions.
double firstX(const h6xx4::Frame &frame, long n, const ScreenWindow &window)
{
    double offset = window.roll ? 0 : window.offset_divs;
    return recordExtent(n, frame.settings.depth, frame.settings.trigger_position, frame.sample_rate, window).first
           - offset;
}

} // namespace

RecordExtent recordExtent(long n, uint32_t depth, uint8_t trigger_position, double sample_rate,
                          const ScreenWindow &window)
{
    const double half = DIVS_TIME / 2;
    double first = window.roll ? half - (n - 1) / window.samples_per_div
                               : -half + DIVS_TIME * window.trigger_fraction
                                     - trigger_index(depth, trigger_position, sample_rate) / window.samples_per_div;
    return {first, first + (n - 1) / window.samples_per_div};
}

std::pair<double, double> offsetLimits(const RecordExtent &extent)
{
    const double half = DIVS_TIME / 2;
    return {std::min(0.0, extent.first + half), std::max(0.0, extent.last - half)};
}

std::pair<long, long> screenRange(const h6xx4::Frame &frame, int channel, const ScreenWindow &window)
{
    return samplesOnScreen(frame, static_cast<long>(frame.codes[channel].size()), window);
}

std::pair<long, long> samplesOnScreen(const h6xx4::Frame &frame, long n, const ScreenWindow &window)
{
    const double half = DIVS_TIME / 2;
    const double x0 = firstX(frame, n, window);
    const double dx = 1.0 / window.samples_per_div;
    long first = std::max(0L, static_cast<long>(std::ceil((-half - x0) / dx)) - 1);
    long last = std::min(n - 1, static_cast<long>(std::floor((half - x0) / dx)) + 1);
    return {first, last};
}

std::pair<long, long> samplesBetween(const h6xx4::Frame &frame, long n, const ScreenWindow &window, double x_from,
                                     double x_to)
{
    const double x0 = firstX(frame, n, window);
    const double dx = 1.0 / window.samples_per_div;
    long first = std::max(0L, static_cast<long>(std::ceil((std::min(x_from, x_to) - x0) / dx)));
    long last = std::min(n - 1, static_cast<long>(std::floor((std::max(x_from, x_to) - x0) / dx)));
    return {first, last};
}

const char *interpolationName(Interpolation i)
{
    static const char *const names[INTERPOLATION_COUNT] = {"step", "linear", "sinc"};
    return names[static_cast<int>(i)];
}

namespace {

constexpr int LANCZOS_A = 8; // lobes of the window on each side

double lanczos(double x)
{
    if (x == 0)
        return 1;
    if (std::fabs(x) >= LANCZOS_A)
        return 0;
    constexpr double PI = 3.14159265358979323846;
    double px = PI * x;
    return LANCZOS_A * std::sin(px) * std::sin(px / LANCZOS_A) / (px * px);
}

} // namespace

namespace {

// Joins samples 0..n-1, value(i) each, as interpolation says; y maps a
// value (also an interpolated one) to screen divisions.
template <class Value, class Y>
Trace drawSamples(const h6xx4::Frame &frame, long n, Value value, Y y, const ScreenWindow &window,
                  Interpolation interpolation)
{
    Trace t;
    if (n == 0)
        return t;
    // Pairs of maxima and minima are no samples of a signal to reconstruct.
    if (interpolation == Interpolation::Sinc && frame.settings.peak_detect)
        interpolation = Interpolation::Linear;
    const int steps = interpolation == Interpolation::Sinc && window.samples_per_div < SINC_POINTS_PER_DIV
                          ? int(std::ceil(SINC_POINTS_PER_DIV / window.samples_per_div))
                          : 1;
    const double x0 = firstX(frame, n, window);
    const double dx = 1.0 / window.samples_per_div;
    auto [first, last] = samplesOnScreen(frame, n, window);
    if (first > last)
        return t;
    auto point = [&](double x, float yDivs) {
        t.push_back(static_cast<float>(x));
        t.push_back(yDivs);
    };
    if (interpolation == Interpolation::Step) {
        t.reserve(4 * static_cast<size_t>(last - first + 1));
        for (long i = first; i <= last; i++) {
            point(x0 + i * dx, y(value(i)));
            if (i < last)
                point(x0 + (i + 1) * dx, y(value(i)));
        }
    } else if (steps > 1) {
        t.reserve(2 * static_cast<size_t>((last - first) * steps + 1));
        for (long i = first; i <= last; i++) {
            for (int k = 0; k < (i < last ? steps : 1); k++) {
                double pos = i + double(k) / steps;
                double v = value(i);
                if (k > 0) {
                    double sum = 0, weights = 0;
                    for (long j = std::max(0L, i - LANCZOS_A + 1); j <= std::min(n - 1, i + LANCZOS_A); j++) {
                        double w = lanczos(pos - j);
                        sum += w * value(j);
                        weights += w;
                    }
                    v = sum / weights; // normalised, so that the record ends do not sag
                }
                point(x0 + pos * dx, y(v));
            }
        }
    } else {
        t.reserve(2 * static_cast<size_t>(last - first + 1));
        for (long i = first; i <= last; i++)
            point(x0 + i * dx, y(value(i)));
    }
    return t;
}

// Vertical screen position of a channel's code, in divisions; inverted
// channels are mirrored about their 0 V code.
float codeDivs(const h6xx4::Frame &frame, const ScreenWindow &window, int channel, double code)
{
    if (window.invert[channel])
        code = 2.0 * frame.settings.level[channel] - code;
    return float((code - h6xx4::SCREEN_CENTER_CODE) / h6xx4::CODES_PER_DIV);
}

} // namespace

std::array<Trace, h6xx4::CHANNELS> traces(const h6xx4::Frame &frame, const ScreenWindow &window,
                                          Interpolation interpolation)
{
    std::array<Trace, h6xx4::CHANNELS> out;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        const auto &codes = frame.codes[ch];
        auto screenY = [&](double code) { return codeDivs(frame, window, ch, code); };
        out[ch] = drawSamples(
            frame, static_cast<long>(codes.size()), [&](long i) { return double(codes[size_t(i)]); }, screenY,
            window, interpolation);
    }
    return out;
}

Trace xyTrace(const h6xx4::Frame &frame, int x_channel, int y_channel, const ScreenWindow &window)
{
    Trace t;
    const auto &xs = frame.codes[x_channel], &ys = frame.codes[y_channel];
    const long n = static_cast<long>(std::min(xs.size(), ys.size()));
    auto [first, last] = samplesOnScreen(frame, n, window);
    if (first > last)
        return t;
    t.reserve(2 * static_cast<size_t>(last - first + 1));
    for (long i = first; i <= last; i++) {
        t.push_back(codeDivs(frame, window, x_channel, xs[size_t(i)]));
        t.push_back(codeDivs(frame, window, y_channel, ys[size_t(i)]));
    }
    return t;
}

Trace valueTrace(const h6xx4::Frame &frame, const std::vector<double> &values, double per_div, double zero_divs,
                 const ScreenWindow &window, Interpolation interpolation)
{
    return drawSamples(
        frame, static_cast<long>(values.size()), [&](long i) { return values[size_t(i)]; },
        [&](double v) { return float(v / per_div + zero_divs); }, window, interpolation);
}

} // namespace processing
