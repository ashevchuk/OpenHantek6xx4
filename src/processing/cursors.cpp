// SPDX-License-Identifier: GPL-2.0-or-later

#include "cursors.h"

#include <cmath>

namespace processing {

const char *cursorShapeName(CursorShape shape)
{
    static const char *const names[CURSOR_SHAPE_COUNT] = {"off", "time", "voltage", "both"};
    return names[static_cast<int>(shape)];
}

CursorScale cursorScale(const h6xx4::Frame &frame, const ScreenWindow &window, int channel, double probe)
{
    CursorScale s;
    if (frame.codes[channel].empty() || !(frame.sample_rate > 0) || !(window.samples_per_div > 0))
        return s;
    s.valid = true;
    s.seconds_per_div = window.samples_per_div / frame.sample_rate;
    s.time_zero_x = window.roll ? DIVS_TIME / 2 : DIVS_TIME * (window.trigger_fraction - 0.5);
    s.volts_per_div = h6xx4::volts_per_code(frame.settings.vdiv[channel], static_cast<float>(probe))
                      * h6xx4::CODES_PER_DIV;
    s.zero_y = (frame.settings.level[channel] - h6xx4::SCREEN_CENTER_CODE) / h6xx4::CODES_PER_DIV;
    return s;
}

CursorReadout cursorReadout(const Cursor &cursor, const CursorScale &scale)
{
    CursorReadout r;
    for (int i = 0; i < 2; i++) {
        r.t[i] = (cursor.x[i] - scale.time_zero_x) * scale.seconds_per_div;
        r.v[i] = (cursor.y[i] - scale.zero_y) * scale.volts_per_div;
    }
    r.dt = r.t[1] - r.t[0];
    r.frequency = r.dt != 0 ? 1 / std::fabs(r.dt) : 0;
    r.dv = r.v[1] - r.v[0];
    return r;
}

} // namespace processing
