// SPDX-License-Identifier: GPL-2.0-or-later

#include "analysis.h"

#include <fftw3.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <tuple>

namespace processing {

namespace {

constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
constexpr double PI = 3.14159265358979323846;
constexpr double HYSTERESIS = 0.1; // of the swing, around the mid level
constexpr double MIN_PERIODS_IN_RECORD = 1.5; // for a frequency
constexpr double RISE_LOW = 0.1, RISE_HIGH = 0.9; // of the amplitude, for rise and fall times
constexpr double EDGE_AGREEMENT_BINS = 1.5; // edge frequency within this many spectrum bins of the peak

struct FftwFree {
    void operator()(double *p) const { fftw_free(p); }
};
using FftwBuffer = std::unique_ptr<double[], FftwFree>;

FftwBuffer fftwAlloc(size_t n)
{
    FftwBuffer b(fftw_alloc_real(n));
    if (!b)
        throw std::bad_alloc();
    return b;
}

// besseli0() and the Kaiser window from "SigPack - the C++ signal
// processing library", as in OpenHantek6022.
double besseli0(double x)
{
    double y = 1.0, s = 1.0, x2 = x * x, n = 1.0;
    while (s > y * 1.0e-9) {
        s *= x2 / 4.0 / (n * n);
        y += s;
        n += 1;
    }
    return y;
}

// Rising and falling crossings of the mid level with hysteresis, as sample
// positions interpolated between the two samples around the mid level.
struct Crossings {
    std::vector<double> rising, falling;
};

Crossings crossings(const std::vector<double> &v, double low, double high)
{
    Crossings c;
    double mid = (low + high) / 2, band = (high - low) * HYSTERESIS;
    int state = 0; // -1 below, +1 above, 0 unknown
    size_t lastMidSide = 0;
    for (size_t i = 0; i < v.size(); i++) {
        if (v[i] > mid + band) {
            if (state == -1) {
                // interpolate the mid crossing between the last sample below mid and the next
                size_t k = lastMidSide;
                while (k + 1 < i && v[k + 1] <= mid)
                    k++;
                double frac = (mid - v[k]) / (v[k + 1] - v[k]);
                c.rising.push_back(double(k) + std::clamp(frac, 0.0, 1.0));
            }
            state = 1;
            lastMidSide = i;
        } else if (v[i] < mid - band) {
            if (state == 1) {
                size_t k = lastMidSide;
                while (k + 1 < i && v[k + 1] >= mid)
                    k++;
                double frac = (v[k] - mid) / (v[k] - v[k + 1]);
                c.falling.push_back(double(k) + std::clamp(frac, 0.0, 1.0));
            }
            state = -1;
            lastMidSide = i;
        }
    }
    return c;
}

// Mean distance from each crossing in from to the next crossing in to.
double meanGap(const std::vector<double> &from, const std::vector<double> &to)
{
    double sum = 0;
    int n = 0;
    size_t j = 0;
    for (double f : from) {
        while (j < to.size() && to[j] <= f)
            j++;
        if (j == to.size())
            break;
        sum += to[j] - f;
        n++;
    }
    return n ? sum / n : NaN;
}

// The most frequent value of each half between lo and hi of v[first..last].
std::pair<double, double> stateLevels(const std::vector<double> &v, long first, long last, double lo, double hi)
{
    const double mid = (lo + hi) / 2;
    std::map<double, int> lower, upper;
    for (long i = first; i <= last; i++)
        (v[size_t(i)] < mid ? lower : upper)[v[size_t(i)]]++;
    auto mode = [](const std::map<double, int> &h, double fallback) {
        auto best = std::max_element(h.begin(), h.end(), [](const auto &a, const auto &b) { return a.second < b.second; });
        return best == h.end() ? fallback : best->first;
    };
    return {mode(lower, lo), mode(upper, hi)};
}

// Position between samples i - 1 and i where v crosses level.
double crossing(const std::vector<double> &v, size_t i, double level)
{
    double a = v[i - 1], b = v[i];
    return double(i - 1) + (b != a ? (level - a) / (b - a) : 0.0);
}

// Mean samples from crossing low to crossing high (rising) or from high to
// low (falling); a transition counts only when it does not turn back first.
double meanTransition(const std::vector<double> &v, double low, double high, bool rising)
{
    double start = NaN, sum = 0;
    int n = 0;
    const double from = rising ? low : high, to = rising ? high : low;
    auto beyond = [rising](double x, double level) { return rising ? x >= level : x <= level; };
    for (size_t i = 1; i < v.size(); i++) {
        if (!beyond(v[i - 1], from) && beyond(v[i], from))
            start = crossing(v, i, from);
        if (beyond(v[i - 1], from) && !beyond(v[i], from))
            start = NaN; // turned back
        if (!std::isnan(start) && !beyond(v[i - 1], to) && beyond(v[i], to)) {
            sum += crossing(v, i, to) - start;
            n++;
            start = NaN;
        }
    }
    return n ? sum / n : NaN;
}

} // namespace

const char *windowFunctionName(WindowFunction w)
{
    static const char *names[WINDOW_FUNCTION_COUNT] = {
        "Rectangular", "Hann",   "Hamming", "Cosine",          "Lanczos",          "Triangular", "Bartlett", "Bartlett-Hann",
        "Gauss",       "Kaiser", "Blackman", "Nuttall", "Blackman-Harris", "Blackman-Nuttall", "Flat top",
    };
    int i = int(w);
    return i >= 0 && i < WINDOW_FUNCTION_COUNT ? names[i] : "";
}

std::vector<double> volts(const h6xx4::Frame &frame, int channel, double probe)
{
    const auto &codes = frame.codes[channel];
    std::vector<double> v(codes.size());
    const auto &s = frame.settings;
    for (size_t i = 0; i < codes.size(); i++)
        v[i] = h6xx4::code_to_volts(codes[i], s.level[channel], s.vdiv[channel], float(probe));
    return v;
}

void Analyzer::buildWindow(WindowFunction w, size_t count)
{
    if (w == windowFunction_ && window_.size() == count)
        return;
    windowFunction_ = w;
    window_.resize(count);
    const int sampleCount = int(count);
    const double N = sampleCount - 1;
    double area = 0;
    auto pW = window_.begin();
    switch (w) {
    case WindowFunction::Hann:
        for (int n = 0; n < sampleCount; ++n)
            area += *pW++ = 0.5 * (1.0 - cos(2.0 * PI * n / N));
        break;
    case WindowFunction::Hamming: {
        double a0 = 0.54; // approximation of a0 = 25.0 / 46.0
        for (int n = 0; n < sampleCount; ++n)
            area += *pW++ = a0 - (1 - a0) * cos(2.0 * PI * n / N);
        break;
    }
    case WindowFunction::Cosine:
        for (int n = 0; n < sampleCount; ++n)
            area += *pW++ = sin(PI * n / N);
        break;
    case WindowFunction::Lanczos:
        for (int n = 0; n < sampleCount; ++n) {
            double p = (2.0 * n / N - 1.0) * PI;
            area += *pW++ = p != 0 ? sin(p) / p : 1;
        }
        break;
    case WindowFunction::Triangular: // same with N+1
        for (int n = 0; n < sampleCount; ++n)
            area += *pW++ = 2.0 / sampleCount * (sampleCount / 2 - std::abs(n - N / 2.0));
        break;
    case WindowFunction::Bartlett: // the original triangle
        for (int n = 0; n < sampleCount; ++n)
            area += *pW++ = 2.0 / N * (N / 2 - std::abs(n - N / 2.0));
        break;
    case WindowFunction::BartlettHann:
        for (int n = 0; n < sampleCount; ++n)
            area += *pW++ = 0.62 - 0.48 * std::abs(n / N - 0.5) - 0.38 * cos(2.0 * PI * n / N);
        break;
    case WindowFunction::Gauss: {
        const double sigma = 0.3;
        for (int n = 0; n < sampleCount; ++n) {
            double x = (n - N / 2.0) / (sigma * N / 2.0);
            area += *pW++ = exp(-x * x / 2);
        }
        break;
    }
    case WindowFunction::Kaiser: {
        const double beta = PI * 2.75; // β = πα
        double bb = besseli0(beta);
        for (int n = 0; n < sampleCount; ++n)
            area += *pW++ = besseli0(beta * sqrt(4.0 * n * (N - n)) / N) / bb;
        break;
    }
    case WindowFunction::Blackman: {
        const double alpha = 0.16;
        for (int n = 0; n < sampleCount; ++n)
            area += *pW++ = (1 - alpha) / 2 - 0.5 * cos(2.0 * PI * n / N) + alpha / 2 * cos(4.0 * PI * n / N);
        break;
    }
    case WindowFunction::Nuttall:
        for (int n = 0; n < sampleCount; ++n)
            area += *pW++ = 0.355768 - 0.487396 * cos(2 * PI * n / N) + 0.144232 * cos(4 * PI * n / N)
                            - 0.012604 * cos(6 * PI * n / N);
        break;
    case WindowFunction::BlackmanHarris:
        for (int n = 0; n < sampleCount; ++n)
            area += *pW++ = 0.35875 - 0.48829 * cos(2 * PI * n / N) + 0.14128 * cos(4 * PI * n / N)
                            - 0.01168 * cos(6 * PI * n / N);
        break;
    case WindowFunction::BlackmanNuttall:
        for (int n = 0; n < sampleCount; ++n)
            area += *pW++ = 0.3635819 - 0.4891775 * cos(2 * PI * n / N) + 0.1365995 * cos(4 * PI * n / N)
                            - 0.0106411 * cos(6 * PI * n / N);
        break;
    case WindowFunction::FlatTop:
        for (int n = 0; n < sampleCount; ++n)
            area += *pW++ = 0.216 - 0.417 * cos(2 * PI * n / N) + 0.277 * cos(4 * PI * n / N)
                            - 0.084 * cos(6 * PI * n / N) + 0.007 * cos(8 * PI * n / N);
        break;
    default:
        for (auto &x : window_)
            area += x = 1.0;
    }
    // Normalise all windows to the rectangular window's area and scale so
    // that a sine of 1 V rms shows as 0 dBV.
    double scale = sampleCount / area * sqrt(0.5);
    for (auto &x : window_)
        x *= scale;
}

std::array<Measurements, h6xx4::CHANNELS> Analyzer::analyze(const h6xx4::Frame &frame, const AnalysisInput &in)
{
    std::array<Measurements, h6xx4::CHANNELS> out;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        Measurements &m = out[ch];
        const auto &codes = frame.codes[ch];
        const int sampleCount = int(codes.size());
        if (sampleCount < 4 || frame.sample_rate <= 0)
            continue;
        m.valid = true;
        m.clipped = std::any_of(codes.begin(), codes.end(), [](uint8_t c) { return c == 0 || c == 255; });
        const auto v = volts(frame, ch, in.probe[ch]);
        const double interval = 1.0 / frame.sample_rate;

        // Extremes of the part on screen.
        auto [first, last] = screenRange(frame, ch, in.screen);
        if (first > last) {
            first = 0;
            last = sampleCount - 1;
        }
        auto [mn, mx] = std::minmax_element(v.begin() + first, v.begin() + last + 1);
        m.vmin = *mn;
        m.vmax = *mx;
        m.vpp = m.vmax - m.vmin;
        std::tie(m.base, m.top) = stateLevels(v, first, last, m.vmin, m.vmax);
        m.amplitude = m.top - m.base;
        m.middle = (m.top + m.base) / 2;
        m.overshoot_positive = m.overshoot_negative = m.rise = m.fall = NaN;
        if (m.amplitude > 0) {
            m.overshoot_positive = (m.vmax - m.top) / m.amplitude;
            m.overshoot_negative = (m.base - m.vmin) / m.amplitude;
            const double low = m.base + RISE_LOW * m.amplitude, high = m.base + RISE_HIGH * m.amplitude;
            m.rise = meanTransition(v, low, high, true) * interval;
            m.fall = meanTransition(v, low, high, false) * interval;
        }

        // DC, AC rms and the windowed AC part for the DFT.
        double dc = 0;
        for (double x : v)
            dc += x;
        dc /= sampleCount;
        buildWindow(in.window, size_t(sampleCount));
        auto windowed = fftwAlloc(size_t(sampleCount));
        double ac2 = 0;
        for (int i = 0; i < sampleCount; i++) {
            double a = v[size_t(i)] - dc;
            ac2 += a * a;
            windowed[size_t(i)] = window_[size_t(i)] * a;
        }
        ac2 /= sampleCount;
        m.dc = dc;
        m.ac = sqrt(ac2);
        m.rms = sqrt(dc * dc + ac2);
        m.dbv = m.rms > 0 ? 20.0 * log10(m.rms) : -INFINITY;

        // Real to half-complex DFT.
        auto hc = fftwAlloc(size_t(sampleCount));
        fftw_plan plan = fftw_plan_r2r_1d(sampleCount, windowed.get(), hc.get(), FFTW_R2HC, FFTW_ESTIMATE);
        fftw_execute(plan);
        fftw_destroy_plan(plan);

        // Power spectrum for display and, normalised, as input of the
        // inverse DFT that gives the autocorrelation.
        const int dftLength = sampleCount / 2;
        const double norm = 1.0 / dftLength / dftLength;
        double *power = windowed.get(); // reused
        m.spectrum.resize(size_t(dftLength + 1));
        m.spectrum_interval = 1.0 / interval / sampleCount;
        const double *fwd = hc.get();
        const double *rev = hc.get() + sampleCount - 1;
        m.spectrum[0] = fwd[0] * fwd[0];
        power[0] = m.spectrum[0] * norm;
        ++fwd;
        int position;
        for (position = 1; position < dftLength; ++position) {
            m.spectrum[size_t(position)] = *fwd * *fwd + *rev * *rev;
            power[position] = m.spectrum[size_t(position)] * norm;
            ++fwd;
            --rev;
        }
        m.spectrum[size_t(position)] = *fwd * *fwd;
        power[position] = m.spectrum[size_t(position)] * norm;
        for (++position; position < sampleCount; ++position)
            power[position] = 0;

        auto correlation = std::move(hc);
        plan = fftw_plan_r2r_1d(sampleCount, power, correlation.get(), FFTW_HC2R, FFTW_ESTIMATE);
        fftw_execute(plan);
        fftw_destroy_plan(plan);

        // Leftmost autocorrelation peak that is followed by a negative minimum.
        int peakCorrPos = 0, maxCorrPos = 0;
        double minCorr = 0, maxCorr = 0;
        for (position = sampleCount / 2; position > 1; --position) {
            double c = correlation[size_t(position)];
            if (c > maxCorr) {
                maxCorr = c;
                maxCorrPos = position;
                minCorr = 0;
            } else if (c < minCorr) {
                minCorr = c;
                maxCorr = 0;
                peakCorrPos = maxCorrPos;
            }
        }

        // Spectrum in dBV, 0 dBV = 1 V rms, floored at the limit.
        const double offset = -20 * log10(double(dftLength));
        double peak = in.spectrum_limit;
        int peakFreqPos = 0;
        position = 0;
        for (auto &x : m.spectrum) {
            double value = x > 0 ? 10 * log10(x) + offset : in.spectrum_limit;
            x = std::max(value, in.spectrum_limit);
            if (x > peak) {
                peak = x;
                peakFreqPos = position;
            }
            ++position;
        }

        // Mid-level crossings of the whole record, for the edge frequency,
        // pulse widths and duty cycle.
        double lo = *std::min_element(v.begin(), v.end()), hi = *std::max_element(v.begin(), v.end());
        Crossings c = hi - lo > 0 ? crossings(v, lo, hi) : Crossings{};

        // The spectrum peak unless the autocorrelation is finer and in its safe range.
        double pF = m.spectrum_interval * peakFreqPos;
        double pC = peakCorrPos ? 1.0 / (interval * peakCorrPos) : 0;
        if (peakFreqPos > peakCorrPos || peakFreqPos > 100 || peakCorrPos < 100 || peakCorrPos > sampleCount / 4)
            m.frequency = pF;
        else
            m.frequency = pC;
        // Whole periods between rising edges are exact even with few periods
        // in the record, where the spectrum resolves only whole bins. They
        // are used when they agree with the spectrum, which rules out
        // signals crossing the mid level more than twice per period.
        if (c.rising.size() >= 2) {
            double edge = double(c.rising.size() - 1) / ((c.rising.back() - c.rising.front()) * interval);
            if (std::fabs(edge - pF) <= EDGE_AGREEMENT_BINS * m.spectrum_interval)
                m.frequency = edge;
        }
        // The record must hold more than one period: the spectrum's first
        // bins come from the record length itself.
        if (m.frequency * sampleCount * interval < MIN_PERIODS_IN_RECORD)
            m.frequency = 0;
        m.period = m.frequency > 0 ? 1.0 / m.frequency : NaN;
        if (m.frequency <= 0)
            m.frequency = NaN;

        // THD: harmonics' power relative to the fundamental's (IEEE).
        m.thd = NaN;
        double f1 = m.frequency / m.spectrum_interval;
        if (f1 >= 1) {
            double p1 = pow(10, m.spectrum[size_t(std::lround(f1))] / 10);
            double pn = 0;
            for (double fn = 2 * f1; fn < dftLength; fn += f1)
                pn += pow(10, m.spectrum[size_t(std::lround(fn))] / 10);
            if (p1 > 0)
                m.thd = sqrt(pn / p1);
        }

        m.cycle_mean = NaN;
        if (c.rising.size() >= 2) {
            auto from = size_t(std::ceil(c.rising.front())), to = size_t(std::ceil(c.rising.back()));
            double sum = 0;
            for (size_t i = from; i < to; i++)
                sum += v[i];
            if (to > from)
                m.cycle_mean = sum / double(to - from);
        }

        m.pulse_positive = m.pulse_negative = m.duty = m.duty_negative = NaN;
        if (hi - lo > 0) {
            double pos = meanGap(c.rising, c.falling), neg = meanGap(c.falling, c.rising);
            if (!std::isnan(pos))
                m.pulse_positive = pos * interval;
            if (!std::isnan(neg))
                m.pulse_negative = neg * interval;
            if (!std::isnan(pos) && !std::isnan(neg)) {
                m.duty = pos / (pos + neg);
                m.duty_negative = 1 - m.duty;
            }
        }
    }
    return out;
}

Trace spectrumTrace(const Measurements &m, double db_per_div, double hz_per_div)
{
    Trace t;
    size_t n = m.spectrum.size();
    if (n < 2)
        return t;
    double dx = hz_per_div > 0 ? m.spectrum_interval / hz_per_div : DIVS_TIME / double(n - 1);
    // bins up to the right edge plus one beyond it
    n = std::min(n, size_t(DIVS_TIME / dx) + 2);
    t.reserve(2 * n);
    for (size_t i = 0; i < n; i++) {
        t.push_back(float(-DIVS_TIME / 2 + i * dx));
        double y = DIVS_VOLTAGE / 2 + m.spectrum[i] / db_per_div;
        t.push_back(float(std::max(y, -DIVS_VOLTAGE / 2)));
    }
    return t;
}

} // namespace processing
