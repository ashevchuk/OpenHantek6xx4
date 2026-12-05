// SPDX-License-Identifier: GPL-2.0-or-later

#include "cursors.h"

#include <algorithm>
#include <cmath>

namespace processing {

const char *cursorShapeName(CursorShape shape)
{
    static const char *const names[CURSOR_SHAPE_COUNT] = {"off", "time", "voltage", "both"};
    return names[static_cast<int>(shape)];
}

bool measuresX(CursorShape shape)
{
    return shape == CursorShape::Time || shape == CursorShape::Both;
}

bool measuresY(CursorShape shape)
{
    return shape == CursorShape::Voltage || shape == CursorShape::Both;
}

Cursors defaultCursors()
{
    Cursors c;
    c[MARKERS].shape = CursorShape::Time;
    c[MARKERS].x = {-DIVS_TIME / 2, DIVS_TIME / 2};
    return c;
}

CursorScale voltageScale(const h6xx4::Frame &frame, const ScreenWindow &window, int channel, double probe)
{
    CursorScale s;
    if (frame.codes[channel].empty() || !(frame.sample_rate > 0) || !(window.samples_per_div > 0))
        return s;
    s.valid = true;
    s.x_per_div = window.samples_per_div / frame.sample_rate;
    s.x_zero = window.roll ? DIVS_TIME / 2 : DIVS_TIME * (window.trigger_fraction - 0.5) - window.offset_divs;
    s.y_per_div = h6xx4::volts_per_code(frame.settings.vdiv[channel], static_cast<float>(probe)) * h6xx4::CODES_PER_DIV;
    s.y_zero = (frame.settings.level[channel] - h6xx4::SCREEN_CENTER_CODE) / h6xx4::CODES_PER_DIV;
    return s;
}

CursorScale spectrumScale(const Measurements &m, double db_per_div, double hz_per_div, double zero_divs)
{
    CursorScale s;
    size_t n = m.spectrum.size();
    if (n < 2 || !(m.spectrum_interval > 0) || !(db_per_div > 0))
        return s;
    s.valid = true;
    s.x_per_div = hz_per_div > 0 ? hz_per_div : m.spectrum_interval * double(n - 1) / DIVS_TIME;
    s.x_zero = -DIVS_TIME / 2;
    s.y_per_div = db_per_div;
    s.y_zero = zero_divs;
    return s;
}

CursorScales cursorScales(const h6xx4::Frame &frame, const ScreenWindow &window, const ScopeSettings &settings,
                          const std::array<Measurements, TRACE_COUNT> &measurements)
{
    CursorScales s;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        s[voltageCursor(ch)] = voltageScale(frame, window, ch, settings.signed_probe(ch));
    for (int ch = h6xx4::CHANNELS - 1; ch >= 0; ch--)
        if (s[voltageCursor(ch)].valid)
            s[MARKERS] = s[voltageCursor(ch)];
    if (measurements[MATH_TRACE].valid && s[MARKERS].valid) {
        CursorScale &m = s[voltageCursor(MATH_TRACE)];
        m = s[MARKERS];
        m.y_per_div = settings.math.scale;
        m.y_zero = settings.math.zero_divs;
    }
    for (int t = 0; t < TRACE_COUNT; t++)
        if (settings.spectrum[t])
            s[spectrumCursor(t)] = spectrumScale(measurements[t], settings.spectrum_db_per_div,
                                                 settings.spectrum_hz_per_div, settings.spectrum_zero_divs[t]);
    return s;
}

CursorReadout cursorReadout(const Cursor &cursor, const CursorScale &scale)
{
    CursorReadout r;
    for (int i = 0; i < 2; i++) {
        r.x[i] = (cursor.x[i] - scale.x_zero) * scale.x_per_div;
        r.y[i] = (cursor.y[i] - scale.y_zero) * scale.y_per_div;
    }
    r.dx = r.x[1] - r.x[0];
    r.inverse = r.dx != 0 ? 1 / std::fabs(r.dx) : 0;
    r.dy = r.y[1] - r.y[0];
    return r;
}

void wheelMarkers(std::array<double, 2> &x, double clicks, bool narrow, bool fine)
{
    constexpr double STEP = 0.1;            // divisions per wheel click
    constexpr double NARROWEST = 0.02;      // the highest zoom, 500x
    constexpr double NARROW_FINE_BELOW = 1; // narrower than this: smaller narrowing steps
    const double left = -DIVS_TIME / 2, right = DIVS_TIME / 2;
    double &m1 = x[0], &m2 = x[1];
    if (m1 > m2)
        std::swap(m1, m2);
    double step = clicks * STEP;
    double width = m2 - m1;
    if (narrow) {
        if (width <= NARROW_FINE_BELOW)
            step *= 0.1;
        if (width - 2 * step >= NARROWEST) {
            m1 = std::max(left, m1 + step);
            m2 = std::min(right, m2 - step);
        } else {
            double mid = (m1 + m2) / 2;
            m1 = mid - NARROWEST / 2;
            m2 = mid + NARROWEST / 2;
        }
        return;
    }
    if (fine)
        step *= width < STEP ? width : 0.1;
    step = step < 0 ? std::max(step, left - m1) : std::min(step, right - m2);
    m1 += step;
    m2 += step;
}

} // namespace processing
