// SPDX-License-Identifier: GPL-2.0-or-later
//
// Measurement cursors: a pair of markers per channel, in screen divisions,
// and their readouts in seconds and volts. The cursor model follows
// OpenHantek6022 (openhantek/src/scopesettings.h, DsoSettingsScopeCursor).

#pragma once

#include "traces.h"

#include <array>

namespace processing {

enum class CursorShape { Off, Time, Voltage, Both };
constexpr int CURSOR_SHAPE_COUNT = 4;
const char *cursorShapeName(CursorShape shape);

struct Cursor {
    CursorShape shape = CursorShape::Off;
    // Marker positions in divisions: x from -5 to 5, y from -4 to 4.
    std::array<double, 2> x{-1, 1};
    std::array<double, 2> y{-1, 1};
};

// How screen divisions of a channel translate into time and voltage, for
// the frame that is on screen (not the current settings, which may have
// changed while acquisition is stopped).
struct CursorScale {
    bool valid = false;
    double seconds_per_div = 0;
    double time_zero_x = 0; // x of t = 0: the trigger, or the newest sample in roll
    double volts_per_div = 0;
    double zero_y = 0; // y of 0 V
};

CursorScale cursorScale(const h6xx4::Frame &frame, const ScreenWindow &window, int channel, double probe);

struct CursorReadout {
    std::array<double, 2> t{}; // relative to the trigger (roll: to the newest sample)
    double dt = 0;             // t[1] - t[0]
    double frequency = 0;      // 1 / |dt|; 0 when dt is 0
    std::array<double, 2> v{};
    double dv = 0; // v[1] - v[0]
};

CursorReadout cursorReadout(const Cursor &cursor, const CursorScale &scale);

} // namespace processing
