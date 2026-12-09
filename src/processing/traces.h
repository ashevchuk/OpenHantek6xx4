// SPDX-License-Identifier: GPL-3.0-or-later
//
// Screen coordinates of a frame's samples, in divisions: x from -5 (left)
// to +5 (right), y from -4 (bottom) to +4 (top), screen code 128 at y = 0.

#pragma once

#include <h6xx4/device.h>

#include <array>
#include <utility>
#include <vector>

namespace processing {

constexpr double DIVS_TIME = 10.0;
constexpr double DIVS_VOLTAGE = 8.0;

// What the screen shows of a frame.
struct ScreenWindow {
    // Samples per horizontal division.
    double samples_per_div;
    // Triggered frames: where the trigger sample sits on screen, as a
    // fraction of the width (0 = left edge). Roll frames: unused; the newest
    // sample is at the right edge.
    double trigger_fraction;
    bool roll;
    // Triggered frames: the view moved within the record by this many
    // divisions (positive: later samples); roll frames: unused.
    double offset_divs = 0;
    // Channels drawn mirrored about their 0 V position.
    std::array<bool, h6xx4::CHANNELS> invert{};
};

// Interleaved x, y per sample, only for samples on screen plus one beyond
// each edge so that lines reach the border.
using Trace = std::vector<float>;

// How the trace joins the samples. Sinc reconstructs the band-limited
// signal between samples (Lanczos-windowed sin(x)/x) where there are fewer
// than SINC_POINTS_PER_DIV samples per division, and joins them with lines
// otherwise.
enum class Interpolation { Step, Linear, Sinc };
constexpr int INTERPOLATION_COUNT = 3;
const char *interpolationName(Interpolation i);
constexpr double SINC_POINTS_PER_DIV = 100;

std::array<Trace, h6xx4::CHANNELS> traces(const h6xx4::Frame &frame, const ScreenWindow &window,
                                          Interpolation interpolation = Interpolation::Linear);

// X-Y display: for each sample on screen in the Y-T view, x and y are the
// vertical screen positions (divisions, inversion applied) of x_channel
// and y_channel, so each channel keeps its V/div and position.
Trace xyTrace(const h6xx4::Frame &frame, int x_channel, int y_channel, const ScreenWindow &window);

// Values of the frame's samples (the math channel) drawn with per_div
// value units per division and value 0 at zero_divs from the centre.
Trace valueTrace(const h6xx4::Frame &frame, const std::vector<double> &values, double per_div, double zero_divs,
                 const ScreenWindow &window, Interpolation interpolation);

// First and last sample index of a channel that traces() draws: the samples
// on screen plus one beyond each edge. first > last when none is on screen.
std::pair<long, long> screenRange(const h6xx4::Frame &frame, int channel, const ScreenWindow &window);
// The same for n samples placed as the frame's channels.
std::pair<long, long> samplesOnScreen(const h6xx4::Frame &frame, long n, const ScreenWindow &window);
// Samples between two screen positions x (divisions), clipped to the record of n samples.
std::pair<long, long> samplesBetween(const h6xx4::Frame &frame, long n, const ScreenWindow &window, double x_from,
                                     double x_to);

// x of the first and last sample of a record of n samples when the view is
// not moved, in divisions; with the trigger and roll placement of traces().
struct RecordExtent {
    double first;
    double last;
};
RecordExtent recordExtent(long n, uint32_t depth, uint8_t trigger_position, double sample_rate,
                          const ScreenWindow &window);
// The view offsets that keep the screen within the record (both 0 when the
// record is shorter than the screen on that side).
std::pair<double, double> offsetLimits(const RecordExtent &extent);

// Index of the sample where the signal crossed the trigger level, in a frame
// of depth samples; sample_rate 0 (unknown) leaves out the trigger latency.
long trigger_index(uint32_t depth, uint8_t trigger_position, double sample_rate);

} // namespace processing
