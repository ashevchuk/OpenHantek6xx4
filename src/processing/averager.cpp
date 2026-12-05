// SPDX-License-Identifier: GPL-3.0-or-later

#include "averager.h"

#include <cmath>

namespace processing {

void Averager::reset()
{
    frames_ = 0;
    for (auto &s : sums_)
        s.clear();
}

h6xx4::Frame Averager::add(const h6xx4::Frame &frame, int count)
{
    bool restart = count != count_;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        restart = restart || sums_[ch].size() != frame.codes[ch].size();
    if (restart) {
        reset();
        count_ = count;
        for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
            sums_[ch].assign(frame.codes[ch].size(), 0.0f);
    }
    if (frames_ < count_)
        frames_++;
    const float weight = 1.0f / float(frames_);
    h6xx4::Frame out = frame;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        auto &avg = sums_[ch];
        const auto &codes = frame.codes[ch];
        for (size_t i = 0; i < codes.size(); i++) {
            avg[i] += (float(codes[i]) - avg[i]) * weight;
            out.codes[ch][i] = static_cast<uint8_t>(std::lround(avg[i]));
        }
    }
    return out;
}

} // namespace processing
