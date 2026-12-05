// SPDX-License-Identifier: GPL-3.0-or-later
//
// Autoset: a sequence of captures that chooses V/div and the vertical
// position of every enabled channel with a signal, the timebase from the
// trigger source frequency and the trigger level and slope. The caller
// captures a frame with captureSettings() and passes it to next() until
// finished().

#pragma once

#include "analysis.h"
#include "scopesettings.h"

#include <array>

namespace processing {

enum class AutosetOutcome {
    Done,
    NoPeriodicSignal, // vertical settings applied, timebase unchanged
    NoSignal,         // settings unchanged
};

class Autoset {
public:
    explicit Autoset(const ScopeSettings &user);

    bool finished() const { return phase_ == Phase::Finished; }
    // Settings of the next capture.
    const ScopeSettings &captureSettings() const { return capture_; }
    // A frame captured with captureSettings().
    void next(const h6xx4::Frame &frame);

    // When finished: the settings to use and how autoset ended.
    const ScopeSettings &result() const { return result_; }
    AutosetOutcome outcome() const { return outcome_; }

private:
    enum class Phase { VerticalFast, SearchFast, VerticalSlow, SearchSlow, Finished };
    enum class Channel { Pending, Signal, NoSignal };

    void startVertical(Phase phase);
    void vertical(const h6xx4::Frame &frame);
    void startSearch(Phase phase);
    void search(const h6xx4::Frame &frame);
    // Settles one channel from its codes; returns true when it is settled.
    bool settleChannel(int ch, uint8_t lo, uint8_t hi, bool lastTry);
    void startSlowFromSeen();
    void finishVertical();
    void finish(AutosetOutcome outcome, int timebase);

    ScopeSettings user_;
    ScopeSettings capture_;
    ScopeSettings result_;
    AutosetOutcome outcome_ = AutosetOutcome::NoSignal;
    Phase phase_ = Phase::VerticalFast;
    int captures_ = 0; // in the current vertical phase
    size_t candidate_ = 0;
    std::array<Channel, h6xx4::CHANNELS> state_{};
    std::array<int, h6xx4::CHANNELS> lowestVdiv_{}; // more sensitive ranges clipped
    std::array<double, h6xx4::CHANNELS> vmin_{}, vmax_{}; // envelope at the probe tip
    std::array<double, h6xx4::CHANNELS> largestSwing_{}; // in the current vertical phase
    std::array<double, h6xx4::CHANNELS> seenLow_{}, seenHigh_{}; // the envelope of the largest swing
    double triggerVolts_ = 0;
    Analyzer analyzer_;
};

} // namespace processing
