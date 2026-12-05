// SPDX-License-Identifier: GPL-2.0-or-later
//
// Measurement cursors: a pair of markers in screen divisions and their
// readouts in physical units. As in OpenHantek6022 (openhantek/src/
// scopesettings.h, DsoSettingsScopeCursor), there is one cursor for the
// zoom markers, one per trace (the channels and the math channel) and one
// per trace's spectrum.

#pragma once

#include "analysis.h"
#include "scopesettings.h"
#include "traces.h"

#include <array>

namespace processing {

enum class CursorShape { Off, Time, Voltage, Both };
constexpr int CURSOR_SHAPE_COUNT = 4;
const char *cursorShapeName(CursorShape shape);

// Cursor indices: the markers, then the traces (channels 0..3, MATH_TRACE),
// then their spectra.
constexpr int MARKERS = 0;
constexpr int CURSOR_COUNT = 1 + 2 * TRACE_COUNT;
constexpr int voltageCursor(int trace) { return 1 + trace; }
constexpr int spectrumCursor(int trace) { return 1 + TRACE_COUNT + trace; }
// The trace a voltage or spectrum cursor belongs to.
constexpr int cursorChannel(int cursor) { return (cursor - 1) % TRACE_COUNT; }
constexpr bool isSpectrumCursor(int cursor) { return cursor > TRACE_COUNT; }

// Shape names the horizontal axis "time" and the vertical "voltage"; on a
// spectrum cursor they measure frequency and level.
bool measuresX(CursorShape shape);
bool measuresY(CursorShape shape);

struct Cursor {
    CursorShape shape = CursorShape::Off;
    // Marker positions in divisions: x from -5 to 5, y from -4 to 4.
    std::array<double, 2> x{-1, 1};
    std::array<double, 2> y{-1, 1};
};

using Cursors = std::array<Cursor, CURSOR_COUNT>;
// The markers start at the screen edges, so the zoom shows the whole screen.
Cursors defaultCursors();

// How screen divisions translate into physical units, for what is on
// screen (not the current settings, which may have changed while
// acquisition is stopped).
struct CursorScale {
    bool valid = false;
    double x_per_div = 0; // seconds or hertz
    double x_zero = 0;    // x of t = 0 (trigger, newest sample in roll) or 0 Hz
    double y_per_div = 0; // volts or dB
    double y_zero = 0;    // y of 0 V or 0 dBV
};

CursorScale voltageScale(const h6xx4::Frame &frame, const ScreenWindow &window, int channel, double probe);
// The spectrum as spectrumTrace() draws it.
CursorScale spectrumScale(const Measurements &m, double db_per_div, double hz_per_div,
                          double zero_divs = DIVS_VOLTAGE / 2);

using CursorScales = std::array<CursorScale, CURSOR_COUNT>;
// Scales of all cursors of a frame captured with settings, measurements
// per trace (the math channel's not valid when it is off); the markers take
// the time scale of the first channel that has one.
CursorScales cursorScales(const h6xx4::Frame &frame, const ScreenWindow &window, const ScopeSettings &settings,
                          const std::array<Measurements, TRACE_COUNT> &measurements);

struct CursorReadout {
    std::array<double, 2> x{}; // t from the trigger (roll: the newest sample), or f
    double dx = 0;             // x[1] - x[0]
    double inverse = 0;        // 1 / |dx|; 0 when dx is 0
    std::array<double, 2> y{}; // V or dBV
    double dy = 0;             // y[1] - y[0]
};

CursorReadout cursorReadout(const Cursor &cursor, const CursorScale &scale);

// Mouse wheel on a marker pair, as OpenHantek6022's GlScope::wheelEvent:
// steps of 0.1 division per wheel click shift the pair within the screen;
// with narrow, the pair narrows (zooms in, clicks > 0) or widens; fine
// makes shifts ten times smaller, or a tenth of the pair's width when it is
// narrower than 0.1 division. The markers end up ordered.
void wheelMarkers(std::array<double, 2> &x, double clicks, bool narrow, bool fine);

} // namespace processing
