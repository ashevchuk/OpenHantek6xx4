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
};

// Interleaved x, y per sample, only for samples on screen plus one beyond
// each edge so that lines reach the border.
using Trace = std::vector<float>;

std::array<Trace, h6xx4::CHANNELS> traces(const h6xx4::Frame &frame, const ScreenWindow &window);

// First and last sample index of a channel that traces() draws: the samples
// on screen plus one beyond each edge. first > last when none is on screen.
std::pair<long, long> screenRange(const h6xx4::Frame &frame, int channel, const ScreenWindow &window);

// Index of the trigger sample in a frame of depth samples.
long trigger_index(uint32_t depth, uint8_t trigger_position);

} // namespace processing
