// SPDX-License-Identifier: GPL-3.0-or-later
//
// Zero-offset self-calibration, ported from hantek6254-linux
// (hantek6254/calibration.py and the calibrate command of hantek6254.py),
// which follows the vendor SDK.
//
// With the input at 0 V, the offset DAC values that put the trace at screen
// codes 0 and 255 are found on 100 mV, 1 V and 10 V/div for the three
// timebase columns of the offset table; the other ranges are derived from
// these rows by the device. The SDK bisects until the integer mean code is
// 10 and 245; its truncation and the 1.28-code ADC steps leave both points
// about half a code high, which the divisors turn into tens of codes on
// 2 mV/div. Here the mean code is measured at many DAC values across the
// linear range and a straight line is fitted, which averages the steps out.

#pragma once

#include "device.h"

#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace h6xx4 {

using OffsetTable = std::array<uint16_t, CAL_OFFSET_LEN>;

class CalibrationError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

namespace calibration {

constexpr std::array<int, 3> VDIV_ROWS = {5, 8, 11};      // 100 mV, 1 V, 10 V/div
constexpr std::array<int, 3> TIMEBASE_STEPS = {6, 7, 8};  // 200 ns, 500 ns, 1 us/div
constexpr int STORE_BIAS = 5; // added by the SDK's EEPROM write

struct Point {
    int channel;
    int vdiv;
    int timebase;
    bool operator<(const Point &o) const
    {
        return std::tie(channel, vdiv, timebase) < std::tie(o.channel, o.vdiv, o.timebase);
    }
};

// DAC values that put the trace at codes 0 and 255.
struct DacPair {
    int code0;
    int code255;
};

// Offset table column of a timebase (0 up to 200 ns, 2 at 500 ns, 4 above).
int column(int timebase);
// Index of the code-0 value; the code-255 value follows it.
int table_index(int channel, int vdiv, int timebase);

// Least-squares code = offset + slope * dac.
struct Line {
    double offset;
    double slope;
};
Line fit_line(const std::vector<std::pair<int, double>> &points);

// measure(dac) returns the mean code at that DAC value; the code rises with
// the DAC value. Throws CalibrationError on a clipped or falling trace.
DacPair calibrate_point(const std::function<double(int)> &measure);

// The stored table (as in the EEPROM) with the calibrated points replaced,
// the storage bias added and the table marked valid.
OffsetTable store(const OffsetTable &stored, const std::map<Point, DacPair> &results);

// Problems that make results implausible, empty when they look right.
// Every point's code-0 to code-255 span is checked against the median span
// of the results; when the stored table is a calibrated one (as in the
// EEPROM, with the storage bias), each point is also checked against it:
// legitimate calibrations stay within about one screen code of each other.
std::vector<std::string> implausible(const std::map<Point, DacPair> &results, const OffsetTable &stored,
                                     bool storedCalibrated);
constexpr double MAX_SHIFT_CODES = 8;      // against the stored table, in screen codes
constexpr double MAX_SPAN_CHANGE = 0.05;   // against the stored table
constexpr double MAX_SPAN_SPREAD = 0.10;   // against the median of the results

std::vector<uint8_t> encode_image(const OffsetTable &values);
OffsetTable decode_image(const std::vector<uint8_t> &image);

struct Progress {
    Point point;
    int done;  // points finished, including this one
    int total;
    DacPair result;
};

// Calibrates the given channels (0-based) on the device; the inputs must be
// at 0 V. Returns the results per point; the EEPROM is not touched.
// Stops with CalibrationError("cancelled") when cancel becomes true.
std::map<Point, DacPair> run(Device &device, const std::vector<int> &channels,
                             const std::function<void(const Progress &)> &progress,
                             const std::atomic<bool> &cancel,
                             std::chrono::milliseconds capture_timeout = std::chrono::seconds(5));

} // namespace calibration
} // namespace h6xx4
