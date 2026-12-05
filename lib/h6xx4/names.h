// SPDX-License-Identifier: GPL-3.0-or-later
//
// Short names of the V/div, timebase and coupling settings, as the
// hantek6254-linux tool spells them ("2mV", "500ms", "AC").

#pragma once

#include "protocol.h"

#include <array>
#include <string_view>

namespace h6xx4 {

constexpr std::array<std::string_view, NUM_VDIVS> VDIV_NAMES = {
    "2mV", "5mV", "10mV", "20mV", "50mV", "100mV", "200mV", "500mV", "1V", "2V", "5V", "10V",
};

constexpr std::array<std::string_view, NUM_TIMEBASES> TIMEBASE_NAMES = {
    "2ns", "5ns", "10ns", "20ns", "50ns", "100ns", "200ns", "500ns", "1us",
    "2us", "5us", "10us", "20us", "50us", "100us", "200us", "500us", "1ms",
    "2ms", "5ms", "10ms", "20ms", "50ms", "100ms", "200ms", "500ms", "1s",
    "2s", "5s", "10s", "20s", "50s", "100s", "200s", "500s", "1000s",
};

constexpr std::array<std::string_view, 3> COUPLING_NAMES = {"DC", "AC", "GND"};

// Index of name in names, or -1.
template <size_t N>
int name_index(const std::array<std::string_view, N> &names, std::string_view name)
{
    for (size_t i = 0; i < N; i++)
        if (names[i] == name)
            return static_cast<int>(i);
    return -1;
}

} // namespace h6xx4
