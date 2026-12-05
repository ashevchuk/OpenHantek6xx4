// SPDX-License-Identifier: GPL-3.0-or-later
//
// Limits of the supported device in one place; everything above the
// protocol layer takes them from here instead of repeating constants.

#pragma once

#include "protocol.h"

#include <array>
#include <cstdint>

namespace h6xx4 {

struct DeviceDescription {
    uint16_t usb_vendor;
    uint16_t usb_product;
    int channels;
    int first_roll_timebase;
    double sample_clock;
    // Samples per channel; the longest three are the limits for 3-4, 2 and 1
    // channels (see max_depth()).
    std::array<uint32_t, 5> record_lengths;
    std::array<uint16_t, 7> probe_factors;
    // Seconds from the signal crossing the trigger level to the sample the
    // read address puts at the trigger position, left after the delay that
    // start_address() takes off (measured on edges of 5 ns rise time, the
    // same for 1, 2 and 4 channels and both slopes).
    double trigger_latency;
};

constexpr DeviceDescription HANTEK_6254BD = {
    0x04b5,
    0x6cde,
    CHANNELS,
    FIRST_ROLL_TIMEBASE,
    SAMPLE_CLOCK,
    {4096, 8192, 15872, 32256, 65024},
    {1, 10, 20, 50, 100, 500, 1000},
    8e-9,
};

} // namespace h6xx4
