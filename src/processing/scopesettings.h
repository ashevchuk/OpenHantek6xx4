// SPDX-License-Identifier: GPL-3.0-or-later
//
// The application's scope settings, in user terms (volts, percent, names),
// and their translation into device settings and the screen window.

#pragma once

#include "analysis.h"
#include "mathchannel.h"
#include "traces.h"

#include <h6xx4/protocol.h>

#include <array>
#include <map>
#include <string>

namespace processing {

enum class Sweep { Auto, Normal, Single };
enum class TriggerType { Edge, PulseWidth };
// Y-T, or X-Y of two channels drawn as lines or dots.
enum class DisplayFormat { YT, XYLines, XYDots };
constexpr int DISPLAY_FORMAT_COUNT = 3;
const char *displayFormatName(DisplayFormat f);

struct ChannelSettings {
    bool enabled = false;
    int vdiv = 8; // index into h6xx4::vdivs, at the scope input
    h6xx4::Coupling coupling = h6xx4::DC;
    double probe = 1;
    int zero_code = h6xx4::SCREEN_CENTER_CODE; // screen code (0..255) of 0 V: the vertical position
    bool bandwidth_limit = false;
    bool invert = false; // display and measurements only; the trigger sees the signal
};

// Protocol decoding of the frames (display only); an empty protocol is off.
struct DecodeSettings {
    std::string protocol;                        // "uart", "i2c", ... (src/decode)
    std::map<std::string, int> channels;         // decoder channel id -> scope channel 0..3
    std::map<std::string, std::string> options;  // decoder option id -> value as text
    std::array<double, h6xx4::CHANNELS> threshold{1.4, 1.4, 1.4, 1.4}; // logic threshold, volts at the probe tip

    bool operator==(const DecodeSettings &o) const
    {
        return protocol == o.protocol && channels == o.channels && options == o.options && threshold == o.threshold;
    }
    bool operator!=(const DecodeSettings &o) const { return !(*this == o); }
};

struct ScopeSettings {
    std::array<ChannelSettings, h6xx4::CHANNELS> channels = {{{true}, {}, {}, {}}};
    int timebase = 17;      // index into h6xx4::timebases; 1 ms/div
    double sample_rate = 0; // per channel; 0 takes the rate from the timebase
    uint32_t record_length = 4096;
    double view_offset = 0; // divisions the view is moved within the record; display only
    bool peak_detect = false;
    int average = 1; // frames averaged; 1 is off (display only, not in roll mode)
    Interpolation interpolation = Interpolation::Sinc; // display only
    DisplayFormat format = DisplayFormat::YT;          // display only
    int xy_x = 0;                                      // X-Y: channel on x, display only
    int xy_y = 1;                                      // X-Y: channel on y, display only
    int trigger_source = 0;
    bool trigger_falling = false;
    TriggerType trigger_type = TriggerType::Edge;
    double pulse_width = 1e-3; // seconds; the trigger point is the end of the pulse
    uint8_t pulse_condition = h6xx4::PULSE_EQUAL;
    bool pulse_positive = true;
    double trigger_volts = 0; // at the probe tip
    int trigger_position = 50; // percent of the record before the trigger
    Sweep sweep = Sweep::Auto;

    // Per trace, the math channel's last: whether its spectrum is shown and
    // where its 0 dBV is, in divisions from the centre.
    std::array<bool, TRACE_COUNT> spectrum{};
    std::array<double, TRACE_COUNT> spectrum_zero_divs = {DIVS_VOLTAGE / 2, DIVS_VOLTAGE / 2, DIVS_VOLTAGE / 2,
                                                          DIVS_VOLTAGE / 2, DIVS_VOLTAGE / 2};
    double spectrum_db_per_div = 20;
    double spectrum_hz_per_div = 0; // 0: the full range up to half the sample rate
    WindowFunction window_function = WindowFunction::Hamming;

    MathSettings math; // display only
    DecodeSettings decode;

    uint8_t mask() const;
    // Timebases from 500 ms/div stream in roll mode, unless an explicit
    // sample rate is set.
    bool roll() const;
    double timebase_seconds() const;

    // These settings with the display settings of display (inversion, view
    // offset, interpolation, format, math, spectra): how a frame captured
    // with these settings is shown now.
    ScopeSettings with_display(const ScopeSettings &display) const;
    // Whether the device settings are the same (changes of the display only).
    bool sameDeviceSettings(const ScopeSettings &other) const;
    // Device settings: the trigger level becomes a screen code of the trigger
    // source, clamped to 0..255; the record length is clamped to the longest
    // the enabled channels allow.
    h6xx4::Settings to_device() const;
    // The screen window of frames captured with these settings. With an
    // explicit sample rate the whole record fills the screen.
    ScreenWindow window(double capture_rate) const;

    // The probe factor with the sign of the inversion: volts computed with it
    // are those of the inverted channel.
    double signed_probe(int channel) const;
    // X-Y: the channels on x and y; {-1, -1} while one of them is off.
    std::pair<int, int> xy_channels() const;
    // Values of the math channel for a frame captured with these settings;
    // empty when it is off or a source channel has no samples.
    std::vector<double> math_values(const h6xx4::Frame &frame) const;
    // Volts per division at the probe tip.
    double volts_per_div(int channel) const;
    // Vertical position of a channel's 0 V, in divisions from the centre.
    double zero_divs(int channel) const;
    // Sets the 0 V position, rounded to the nearest screen code.
    void set_zero_divs(int channel, double divs);
    // Trigger level on screen, in divisions from the centre, as the device
    // places it (rounded and clamped to a screen code).
    double trigger_divs() const;
    // Sets the trigger level from a screen position of the trigger source.
    void set_trigger_divs(double divs);
    // Analysis input for frames captured with these settings.
    AnalysisInput analysis_input(double capture_rate) const;
};

} // namespace processing
