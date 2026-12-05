// SPDX-License-Identifier: GPL-2.0-or-later
//
// Measurements and spectrum of a frame. The window functions, the spectrum
// scaling and the frequency estimate (spectrum peak or autocorrelation) are
// taken from OpenHantek6022 (openhantek/src/post/spectrumgenerator.cpp).
// Pulse widths and duty cycle are measured on mid-level crossings, because
// this device triggers in hardware and reports no pulse widths.

#pragma once

#include "traces.h"

#include <h6xx4/device.h>

#include <array>
#include <vector>

namespace processing {

enum class WindowFunction {
    Rectangular,
    Hann,
    Hamming,
    Cosine,
    Lanczos,
    Triangular,
    Bartlett,
    BartlettHann,
    Gauss,
    Kaiser,
    Blackman,
    Nuttall,
    BlackmanHarris,
    BlackmanNuttall,
    FlatTop,
};
constexpr int WINDOW_FUNCTION_COUNT = 15;
const char *windowFunctionName(WindowFunction w);

// Values in volts, seconds, hertz; NaN where a value cannot be measured
// (no full cycle, no signal).
// Values that do not apply (no edges, no periods) are NaN.
struct Measurements {
    bool valid = false;   // the channel has samples
    bool clipped = false; // samples at the ends of the ADC range
    double vmin = 0, vmax = 0, vpp = 0; // of the part on screen
    double dc = 0, ac = 0, rms = 0, dbv = 0;
    double frequency = 0, period = 0;
    double pulse_positive = 0, pulse_negative = 0, duty = 0, duty_negative = 0;
    // State levels of the part on screen: the most frequent value in the
    // upper and the lower half between min and max (IEEE 181).
    double top = 0, base = 0, amplitude = 0, middle = 0;
    double overshoot_positive = 0, overshoot_negative = 0; // of the amplitude
    double rise = 0, fall = 0; // 10 % to 90 % of the amplitude, mean over the record's edges
    double cycle_mean = 0;     // over whole periods between rising edges
    double thd = 0;
    // Spectrum in dBV per bin from 0 Hz up, bin width spectrum_interval Hz.
    std::vector<double> spectrum;
    double spectrum_interval = 0;
};

struct AnalysisInput {
    std::array<double, h6xx4::CHANNELS> probe{1, 1, 1, 1};
    WindowFunction window = WindowFunction::Hamming;
    double spectrum_limit = -100; // dBV floor of the spectrum
    ScreenWindow screen{};
};

class Analyzer {
public:
    std::array<Measurements, h6xx4::CHANNELS> analyze(const h6xx4::Frame &frame, const AnalysisInput &in);
    // Measurements of values per sample of the frame (the math channel), in
    // their own unit; clipped is left false.
    Measurements analyzeValues(const h6xx4::Frame &frame, const std::vector<double> &values, const AnalysisInput &in);

private:
    void buildWindow(WindowFunction w, size_t n);

    WindowFunction windowFunction_ = WindowFunction(-1);
    std::vector<double> window_;
};

// Volts of each sample of a channel at the probe tip.
std::vector<double> volts(const h6xx4::Frame &frame, int channel, double probe);

// Screen coordinates of a spectrum: from 0 Hz at the left edge, hz_per_div
// per division (0: the full range up to half the sample rate over the
// width), 0 dBV at zero_divs from the centre (default: the top edge),
// db_per_div per division; levels below the screen are drawn at its bottom.
Trace spectrumTrace(const Measurements &m, double db_per_div, double hz_per_div,
                    double zero_divs = DIVS_VOLTAGE / 2);

} // namespace processing
