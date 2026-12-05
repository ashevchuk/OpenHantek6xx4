// SPDX-License-Identifier: GPL-3.0-or-later

#include "calibration.h"

#include "names.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace h6xx4::calibration {

namespace {

constexpr int DAC_MIN = 10000;
constexpr int DAC_MAX = 60000;
constexpr int COARSE_STEP = 2500;
constexpr int FIT_POINTS = 24;
constexpr double LINEAR_MARGIN = 8;   // codes kept away from 0 and 255, where the trace clips
constexpr double CODE_MAX = 255;
constexpr int VALUES_PER_CHANNEL = 144;
constexpr int VALUES_PER_ROW = 12;
constexpr uint16_t CAL_GAIN_UNITY = 1024;
// After relays and offset DACs change the input drifts for a while.
constexpr auto FRONTEND_SETTLE = std::chrono::milliseconds(200);
constexpr auto OFFSET_SETTLE = std::chrono::milliseconds(100);

bool linear(double mean)
{
    return LINEAR_MARGIN < mean && mean < CODE_MAX - LINEAR_MARGIN;
}

// Python's round(): half to even.
int round_even(double v)
{
    return static_cast<int>(std::nearbyint(v));
}

} // namespace

int column(int timebase)
{
    if (timebase <= TIMEBASE_STEPS[0])
        return 0;
    return timebase == TIMEBASE_STEPS[1] ? 2 : 4;
}

int table_index(int channel, int vdiv, int timebase)
{
    return channel * VALUES_PER_CHANNEL + vdiv * VALUES_PER_ROW + column(timebase);
}

Line fit_line(const std::vector<std::pair<int, double>> &points)
{
    size_t n = points.size();
    if (n < 2)
        throw CalibrationError("calibration: fewer than two distinct DAC values in the linear range");
    double mx = 0, my = 0;
    for (const auto &[d, c] : points) {
        mx += d;
        my += c;
    }
    mx /= n;
    my /= n;
    double sxx = 0, sxy = 0;
    for (const auto &[d, c] : points) {
        sxx += (d - mx) * (d - mx);
        sxy += (d - mx) * (c - my);
    }
    if (sxx == 0)
        throw CalibrationError("calibration: fewer than two distinct DAC values in the linear range");
    double slope = sxy / sxx;
    return {my - slope * mx, slope};
}

DacPair calibrate_point(const std::function<double(int)> &measure)
{
    std::vector<std::pair<int, double>> coarse;
    for (int dac = DAC_MIN; dac <= DAC_MAX; dac += COARSE_STEP)
        coarse.emplace_back(dac, measure(dac));
    std::vector<int> inside;
    for (const auto &[dac, mean] : coarse)
        if (linear(mean))
            inside.push_back(dac);
    if (inside.size() < 2) {
        std::string means;
        for (const auto &[dac, mean] : coarse)
            means += (means.empty() ? "" : ", ") + std::to_string(round_even(mean));
        throw CalibrationError("calibration: the trace stays clipped (means " + means + "); is the input at 0 V?");
    }
    int low = inside.front() - COARSE_STEP, high = inside.back() + COARSE_STEP;
    std::vector<std::pair<int, double>> points;
    for (const auto &p : coarse)
        if (linear(p.second))
            points.push_back(p);
    for (int k = 0; k < FIT_POINTS; k++) {
        int dac = low + (high - low) * k / (FIT_POINTS - 1);
        double mean = measure(dac);
        if (linear(mean))
            points.emplace_back(dac, mean);
    }
    Line line = fit_line(points);
    if (line.slope <= 0)
        throw CalibrationError("calibration: the code does not rise with the DAC value (slope "
                               + std::to_string(line.slope) + ")");
    return {round_even((0 - line.offset) / line.slope), round_even((CODE_MAX - line.offset) / line.slope)};
}

std::vector<std::string> implausible(const std::map<Point, DacPair> &results, const OffsetTable &stored,
                                     bool storedCalibrated)
{
    std::vector<std::string> problems;
    if (results.empty())
        return problems;
    std::vector<int> spans;
    for (const auto &[p, dac] : results)
        spans.push_back(dac.code255 - dac.code0);
    std::nth_element(spans.begin(), spans.begin() + long(spans.size() / 2), spans.end());
    const double median = spans[spans.size() / 2];
    for (const auto &[p, dac] : results) {
        std::string name = "CH" + std::to_string(p.channel + 1) + " " + std::string(VDIV_NAMES[p.vdiv]) + "/div "
                           + std::string(TIMEBASE_NAMES[p.timebase]) + "/div";
        const int span = dac.code255 - dac.code0;
        if (span <= 0 || std::fabs(span / median - 1) > MAX_SPAN_SPREAD) {
            problems.push_back(name + ": span " + std::to_string(span) + " differs from the others ("
                               + std::to_string(int(median)) + ")");
            continue;
        }
        if (!storedCalibrated)
            continue;
        const int i = table_index(p.channel, p.vdiv, p.timebase);
        const int old0 = stored[i] - STORE_BIAS, old255 = stored[i + 1] - STORE_BIAS;
        const int oldSpan = old255 - old0;
        if (oldSpan <= 0 || std::fabs(double(span) / oldSpan - 1) > MAX_SPAN_CHANGE) {
            problems.push_back(name + ": span " + std::to_string(span) + " against " + std::to_string(oldSpan)
                               + " stored");
            continue;
        }
        const double shift0 = (dac.code0 - old0) * CODE_MAX / oldSpan;
        const double shift255 = (dac.code255 - old255) * CODE_MAX / oldSpan;
        if (std::fabs(shift0) > MAX_SHIFT_CODES || std::fabs(shift255) > MAX_SHIFT_CODES) {
            char text[96];
            std::snprintf(text, sizeof text, ": shifted by %.1f / %.1f screen codes from the stored table", shift0,
                          shift255);
            problems.push_back(name + text);
        }
    }
    return problems;
}

OffsetTable store(const OffsetTable &stored, const std::map<Point, DacPair> &results)
{
    OffsetTable values = stored;
    for (const auto &[p, dac] : results) {
        int i = table_index(p.channel, p.vdiv, p.timebase);
        values[i] = static_cast<uint16_t>((dac.code0 + STORE_BIAS) & 0xffff);
        values[i + 1] = static_cast<uint16_t>((dac.code255 + STORE_BIAS) & 0xffff);
    }
    values.back() = CAL_OFFSET_VALID;
    return values;
}

std::vector<uint8_t> encode_image(const OffsetTable &values)
{
    std::vector<uint8_t> image;
    image.reserve(OFFSET_IMAGE_LEN);
    for (uint16_t v : values) {
        image.push_back(static_cast<uint8_t>(v & 0xff));
        image.push_back(static_cast<uint8_t>(v >> 8));
    }
    return image;
}

OffsetTable decode_image(const std::vector<uint8_t> &image)
{
    if (image.size() != OFFSET_IMAGE_LEN)
        throw CalibrationError("offset table image: " + std::to_string(image.size()) + " bytes, expected "
                               + std::to_string(OFFSET_IMAGE_LEN));
    OffsetTable values;
    for (size_t i = 0; i < values.size(); i++)
        values[i] = static_cast<uint16_t>(image[2 * i] | image[2 * i + 1] << 8);
    return values;
}

std::map<Point, DacPair> run(Device &device, const std::vector<int> &channels,
                             const std::function<void(const Progress &)> &progress,
                             const std::atomic<bool> &cancel, std::chrono::milliseconds capture_timeout)
{
    // The gain correction pivots on the zero level, so it would shift the
    // codes the search measures; the offset table describes the uncorrected
    // front end. The device's own tables are restored afterwards.
    const Calibration original = device.calibration();
    Calibration neutral = original;
    neutral.gains.fill(CAL_GAIN_UNITY);
    device.set_calibration(neutral);

    std::map<Point, DacPair> results;
    int total = static_cast<int>(channels.size() * VDIV_ROWS.size() * TIMEBASE_STEPS.size());
    try {
        for (int ch : channels) {
            for (int vdiv : VDIV_ROWS) {
                for (int timebase : TIMEBASE_STEPS) {
                    Settings s;
                    s.mask = static_cast<uint8_t>(1 << ch);
                    s.vdiv.fill(static_cast<uint8_t>(vdiv));
                    s.level = {192, 160, 96, 64};
                    s.timebase = static_cast<uint8_t>(timebase);
                    s.auto_sweep = true;
                    s.trigger_level = 128;
                    s.trigger_position = 50;
                    s.depth = 4096;
                    device.configure(s);
                    Device::sleep(FRONTEND_SETTLE);

                    auto measure = [&](int dac) {
                        if (cancel)
                            throw CalibrationError("cancelled");
                        device.set_offset_dac(ch, static_cast<uint16_t>(dac));
                        Device::sleep(OFFSET_SETTLE);
                        device.rearm(s);
                        unsigned int status = wait_ready(device, capture_timeout);
                        Frame frame = device.read_frame(s, status);
                        const auto &codes = frame.codes[ch];
                        double sum = 0;
                        for (uint8_t c : codes)
                            sum += c;
                        return sum / codes.size();
                    };
                    Point p{ch, vdiv, timebase};
                    results[p] = calibrate_point(measure);
                    if (progress)
                        progress({p, static_cast<int>(results.size()), total, results[p]});
                }
            }
        }
    } catch (...) {
        device.set_calibration(original);
        throw;
    }
    device.set_calibration(original);
    return results;
}

} // namespace h6xx4::calibration
