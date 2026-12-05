// SPDX-License-Identifier: GPL-3.0-or-later

#include "autoset.h"

#include <algorithm>
#include <cmath>

namespace processing {

namespace {

// Vertical captures use peak detect, so that the envelope includes signals
// faster than the sampling. The fast phase sees everything from about
// 12 Hz up; slow signals (down to about 1 Hz) need the slow phase.
constexpr int VERTICAL_TIMEBASE_FAST = 20; // 10 ms/div, 164 ms per record
constexpr int VERTICAL_TIMEBASE_SLOW = 23; // 100 ms/div, 1.6 s per record
// Timebases tried for the trigger source frequency, from fast to slow, so
// that the first one with enough periods is not an alias.
constexpr int SEARCH_FAST[] = {8, 11, 14, 17, 20}; // 1 us .. 10 ms/div
constexpr int SEARCH_SLOW[] = {24};                // 200 ms/div: 2 periods of 1 Hz in the record
constexpr int LAST_FRAME_TIMEBASE = h6xx4::FIRST_ROLL_TIMEBASE - 1;
constexpr uint32_t AUTOSET_DEPTH = 4096;

constexpr double TARGET_DIVS = 6;            // peak-to-peak height to fit
constexpr double HALF_SCREEN = DIVS_VOLTAGE / 2;
constexpr int RESOLVED_CODES = 20;           // enough codes to choose V/div from one capture
constexpr int TINY_CODES = 3;                // barely visible: try ten times more sensitive
constexpr int DECADE = 3;                    // V/div steps of a factor of ten (1-2-5)
constexpr int MAX_VERTICAL_CAPTURES = 8;
// A signal has at least this peak-to-peak at the scope input, and more
// codes than the ADC noise (+-1 code) at the chosen range.
constexpr double MIN_SIGNAL_INPUT_VOLTS = 0.01;
constexpr int MIN_SIGNAL_CODES = 4;
constexpr double MIN_PERIODS_IN_RECORD = 2;
constexpr double MIN_PERIODS_ON_SCREEN = 2;
constexpr double SWING_FRACTION = 0.5; // a timebase must show this much of the envelope
// A swing below this fraction of one seen before in the fast phase means a
// signal slower than the fast window (it showed in one capture, not in the
// next): the slow phase follows at once.
constexpr double INTERMITTENT_FRACTION = 0.5;
// Swings of fewer codes are mostly quantisation and noise and do not count
// as seen; clipped swings count, as lower bounds.
constexpr int SWING_RESOLVED_CODES = 8;
constexpr uint8_t CODE_MIN = 0, CODE_MAX = 255;

double vdivVolts(int index)
{
    const auto &v = h6xx4::vdivs[index];
    return double(v[0]) / double(v[1]);
}

double timebaseSeconds(int index)
{
    const auto &t = h6xx4::timebases[index];
    return double(t[0]) / double(t[1]);
}

double zeroDivsLimit(int code)
{
    return (code - h6xx4::SCREEN_CENTER_CODE) / double(h6xx4::CODES_PER_DIV);
}

// The most sensitive V/div from lowest up at which the envelope fits
// TARGET_DIVS and, with 0 V placed to centre it, stays on screen (the 0 V
// position is limited to the code range).
std::pair<int, double> fitVertical(double vmin, double vmax, double probe, int lowest)
{
    const double zeroLow = zeroDivsLimit(CODE_MIN), zeroHigh = zeroDivsLimit(CODE_MAX);
    for (int i = lowest; i < h6xx4::NUM_VDIVS; i++) {
        double vpd = vdivVolts(i) * probe;
        if ((vmax - vmin) / vpd > TARGET_DIVS)
            continue;
        double zero = std::clamp(-(vmin + vmax) / 2 / vpd, zeroLow, zeroHigh);
        if (vmax / vpd + zero <= HALF_SCREEN && vmin / vpd + zero >= -HALF_SCREEN)
            return {i, zero};
    }
    int last = h6xx4::NUM_VDIVS - 1;
    return {last, std::clamp(-(vmin + vmax) / 2 / (vdivVolts(last) * probe), zeroLow, zeroHigh)};
}

} // namespace

Autoset::Autoset(const ScopeSettings &user) : user_(user), capture_(user), result_(user)
{
    capture_.sample_rate = 0;
    capture_.record_length = AUTOSET_DEPTH;
    capture_.sweep = Sweep::Auto;
    if (!user.mask()) {
        finish(AutosetOutcome::NoSignal, user.timebase);
        return;
    }
    startVertical(Phase::VerticalFast);
}

void Autoset::startVertical(Phase phase)
{
    phase_ = phase;
    captures_ = 0;
    capture_.timebase = phase == Phase::VerticalFast ? VERTICAL_TIMEBASE_FAST : VERTICAL_TIMEBASE_SLOW;
    capture_.peak_detect = true;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        state_[ch] = capture_.channels[ch].enabled ? Channel::Pending : Channel::NoSignal;
        lowestVdiv_[ch] = 0;
        largestSwing_[ch] = 0;
    }
}

void Autoset::next(const h6xx4::Frame &frame)
{
    switch (phase_) {
    case Phase::VerticalFast:
    case Phase::VerticalSlow:
        vertical(frame);
        break;
    case Phase::SearchFast:
    case Phase::SearchSlow:
        search(frame);
        break;
    case Phase::Finished:
        break;
    }
}

bool Autoset::settleChannel(int ch, uint8_t lo, uint8_t hi, bool lastTry)
{
    auto &c = capture_.channels[ch];
    const double vpc = h6xx4::volts_per_code(unsigned(c.vdiv), float(c.probe));
    const bool clipped = lo == CODE_MIN || hi == CODE_MAX;
    vmin_[ch] = (lo - c.zero_code) * vpc;
    vmax_[ch] = (hi - c.zero_code) * vpc;
    if (clipped) {
        lowestVdiv_[ch] = std::max(lowestVdiv_[ch], c.vdiv + 1);
        if (c.vdiv == h6xx4::NUM_VDIVS - 1 || lastTry)
            return true; // the least sensitive range: the best there is
        c.vdiv = std::min(c.vdiv + DECADE, h6xx4::NUM_VDIVS - 1);
        c.zero_code = h6xx4::SCREEN_CENTER_CODE;
        return false;
    }
    const int pp = hi - lo;
    if (pp < TINY_CODES && c.vdiv > lowestVdiv_[ch] && !lastTry) {
        c.vdiv = std::max(c.vdiv - DECADE, lowestVdiv_[ch]);
        double vpd = vdivVolts(c.vdiv) * c.probe;
        capture_.set_zero_divs(ch, std::clamp(-(vmin_[ch] + vmax_[ch]) / 2 / vpd, zeroDivsLimit(CODE_MIN),
                                              zeroDivsLimit(CODE_MAX)));
        return false;
    }
    auto [vdiv, zero] = fitVertical(vmin_[ch], vmax_[ch], c.probe, lowestVdiv_[ch]);
    bool unchanged = vdiv == c.vdiv;
    c.vdiv = vdiv;
    capture_.set_zero_divs(ch, zero);
    return pp >= RESOLVED_CODES || unchanged || lastTry;
}

void Autoset::vertical(const h6xx4::Frame &frame)
{
    const bool lastTry = ++captures_ >= MAX_VERTICAL_CAPTURES;
    bool pending = false;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        if (state_[ch] != Channel::Pending)
            continue;
        const auto &codes = frame.codes[ch];
        if (codes.empty()) {
            state_[ch] = Channel::NoSignal;
            continue;
        }
        auto [lo, hi] = std::minmax_element(codes.begin(), codes.end());
        bool settled = settleChannel(ch, *lo, *hi, lastTry);
        double swing = vmax_[ch] - vmin_[ch];
        if (phase_ == Phase::VerticalFast && swing < INTERMITTENT_FRACTION * largestSwing_[ch]) {
            startSlowFromSeen();
            return;
        }
        if ((*hi - *lo >= SWING_RESOLVED_CODES || *lo == CODE_MIN || *hi == CODE_MAX) && swing > largestSwing_[ch]) {
            largestSwing_[ch] = swing;
            seenLow_[ch] = vmin_[ch];
            seenHigh_[ch] = vmax_[ch];
        }
        if (!settled) {
            pending = true;
            continue;
        }
        double inputPp = (vmax_[ch] - vmin_[ch]) / capture_.channels[ch].probe;
        bool signal = inputPp >= MIN_SIGNAL_INPUT_VOLTS && *hi - *lo >= MIN_SIGNAL_CODES;
        state_[ch] = signal ? Channel::Signal : Channel::NoSignal;
    }
    if (!pending)
        finishVertical();
}

// The slow phase starts at the ranges that fit the largest swings seen in
// the fast phase, so that it usually needs a single capture.
void Autoset::startSlowFromSeen()
{
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++) {
        if (!(largestSwing_[ch] > 0))
            continue;
        // A clip seen at some range makes the swing a lower bound: start ten
        // times less sensitive than that range, where one capture resolves it.
        int lowest = lowestVdiv_[ch] > 0 ? std::min(lowestVdiv_[ch] - 1 + DECADE, h6xx4::NUM_VDIVS - 1) : 0;
        auto [vdiv, zero] = fitVertical(seenLow_[ch], seenHigh_[ch], capture_.channels[ch].probe, lowest);
        capture_.channels[ch].vdiv = vdiv;
        capture_.set_zero_divs(ch, zero);
    }
    startVertical(Phase::VerticalSlow);
}

void Autoset::finishVertical()
{
    bool fast = phase_ == Phase::VerticalFast;
    int source = -1;
    if (state_[user_.trigger_source] == Channel::Signal)
        source = user_.trigger_source;
    for (int ch = 0; ch < h6xx4::CHANNELS && source < 0; ch++)
        if (state_[ch] == Channel::Signal)
            source = ch;
    if (source < 0) {
        if (fast)
            startVertical(Phase::VerticalSlow);
        else
            finish(AutosetOutcome::NoSignal, user_.timebase);
        return;
    }
    capture_.trigger_source = source;
    startSearch(fast ? Phase::SearchFast : Phase::SearchSlow);
}

void Autoset::startSearch(Phase phase)
{
    phase_ = phase;
    candidate_ = 0;
    capture_.peak_detect = false;
    capture_.timebase = phase == Phase::SearchFast ? SEARCH_FAST[0] : SEARCH_SLOW[0];
}

void Autoset::search(const h6xx4::Frame &frame)
{
    const int src = capture_.trigger_source;
    const auto m = analyzer_.analyze(frame, capture_.analysis_input(frame.sample_rate))[src];
    const double duration = frame.sample_rate > 0 ? frame.codes[src].size() / frame.sample_rate : 0;
    const bool periodic = m.valid && std::isfinite(m.frequency) && m.frequency > 0
                          && m.frequency * duration >= MIN_PERIODS_IN_RECORD
                          && m.vpp >= SWING_FRACTION * (vmax_[src] - vmin_[src]);
    if (periodic) {
        int tb = 0;
        while (tb < LAST_FRAME_TIMEBASE && DIVS_TIME * timebaseSeconds(tb) * m.frequency < MIN_PERIODS_ON_SCREEN)
            tb++;
        // The level from the capture without peak detect: the envelope also
        // holds the ringing at the edges.
        triggerVolts_ = (m.vmin + m.vmax) / 2;
        finish(AutosetOutcome::Done, tb);
        return;
    }
    const bool fast = phase_ == Phase::SearchFast;
    const size_t count = fast ? std::size(SEARCH_FAST) : std::size(SEARCH_SLOW);
    if (++candidate_ < count) {
        capture_.timebase = fast ? SEARCH_FAST[candidate_] : SEARCH_SLOW[candidate_];
        return;
    }
    if (fast)
        startVertical(Phase::VerticalSlow);
    else
        finish(AutosetOutcome::NoPeriodicSignal, user_.timebase);
}

void Autoset::finish(AutosetOutcome outcome, int timebase)
{
    phase_ = Phase::Finished;
    outcome_ = outcome;
    result_ = user_;
    if (outcome == AutosetOutcome::NoSignal)
        return;
    for (int ch = 0; ch < h6xx4::CHANNELS; ch++)
        if (state_[ch] == Channel::Signal) {
            result_.channels[ch].vdiv = capture_.channels[ch].vdiv;
            result_.channels[ch].zero_code = capture_.channels[ch].zero_code;
        }
    const int src = capture_.trigger_source;
    result_.trigger_source = src;
    result_.trigger_volts = outcome == AutosetOutcome::Done ? triggerVolts_ : (vmin_[src] + vmax_[src]) / 2;
    result_.trigger_falling = false;
    if (result_.sweep == Sweep::Single)
        result_.sweep = Sweep::Auto;
    if (outcome == AutosetOutcome::Done) {
        result_.timebase = timebase;
        result_.sample_rate = 0;
        result_.view_offset = 0;
    }
}

} // namespace processing
