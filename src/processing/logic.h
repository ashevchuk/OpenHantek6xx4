// SPDX-License-Identifier: GPL-3.0-or-later
//
// Analog samples to logic levels for the protocol decoders: a threshold
// with hysteresis, so that noise around the threshold does not add edges.

#pragma once

#include <cstdint>
#include <vector>

namespace processing {

// 1 where the signal is high: it becomes high above threshold + hysteresis
// / 2 and low below threshold - hysteresis / 2, and keeps its state in
// between. The state before the first sample is taken from that sample
// against the threshold.
std::vector<uint8_t> toLogic(const std::vector<double> &volts, double threshold, double hysteresis);

// Packs up to eight logic channels into one byte per sample, bit n from
// channels[n]; all channels have the same length.
std::vector<uint8_t> packLogic(const std::vector<std::vector<uint8_t>> &channels);

} // namespace processing
