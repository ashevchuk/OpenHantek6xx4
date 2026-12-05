// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic.h"

namespace processing {

std::vector<uint8_t> toLogic(const std::vector<double> &volts, double threshold, double hysteresis)
{
    std::vector<uint8_t> out(volts.size());
    if (volts.empty())
        return out;
    const double high = threshold + hysteresis / 2, low = threshold - hysteresis / 2;
    bool state = volts[0] > threshold;
    for (size_t i = 0; i < volts.size(); i++) {
        if (volts[i] > high)
            state = true;
        else if (volts[i] < low)
            state = false;
        out[i] = state;
    }
    return out;
}

std::vector<uint8_t> packLogic(const std::vector<std::vector<uint8_t>> &channels)
{
    if (channels.empty())
        return {};
    std::vector<uint8_t> out(channels[0].size());
    for (size_t n = 0; n < channels.size(); n++)
        for (size_t i = 0; i < out.size(); i++)
            out[i] |= uint8_t((channels[n][i] & 1) << n);
    return out;
}

} // namespace processing
