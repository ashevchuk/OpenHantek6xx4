// SPDX-License-Identifier: GPL-3.0-or-later
//
// Averaging of consecutive frames: per sample, the mean of the frames so
// far until there are count of them, then an exponential average with a
// weight of 1/count, as oscilloscopes average. The averaged codes are
// rounded to screen codes again.

#pragma once

#include <h6xx4/device.h>

#include <array>
#include <vector>

namespace processing {

class Averager {
public:
    // Returns the average including frame; starts afresh when the record
    // length of a channel changes or count differs from the previous call.
    h6xx4::Frame add(const h6xx4::Frame &frame, int count);
    void reset();

private:
    int count_ = 0;
    int frames_ = 0;
    std::array<std::vector<float>, h6xx4::CHANNELS> sums_;
};

} // namespace processing
