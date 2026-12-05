// SPDX-License-Identifier: GPL-3.0-or-later
//
// The math channel: two channels combined sample by sample, from their volts
// at the probe tips (inverted channels with their sign), drawn and measured
// like a channel with its own scale and position.

#pragma once

#include <h6xx4/protocol.h>

#include <vector>

namespace processing {

enum class MathOperation { Add, Subtract, Multiply, Divide };
constexpr int MATH_OPERATION_COUNT = 4;
// Index of the math trace after the channels, where per-trace arrays
// (colours) include it.
constexpr int MATH_TRACE = h6xx4::CHANNELS;
constexpr int TRACE_COUNT = MATH_TRACE + 1;

// Name in the settings: "add", "subtract", "multiply", "divide".
const char *mathOperationName(MathOperation op);
// "+", "−", "×", "÷" (UTF-8).
const char *mathOperationSymbol(MathOperation op);
// Unit of the result: "V", "V²" (UTF-8) or "" for a ratio.
const char *mathUnit(MathOperation op);

struct MathSettings {
    bool enabled = false;
    int source_a = 0;
    int source_b = 1;
    MathOperation operation = MathOperation::Subtract;
    double scale = 1;     // result units per division
    double zero_divs = 0; // vertical position of 0, in divisions from the centre

    bool operator==(const MathSettings &o) const
    {
        return enabled == o.enabled && source_a == o.source_a && source_b == o.source_b
               && operation == o.operation && scale == o.scale && zero_divs == o.zero_divs;
    }
    bool operator!=(const MathSettings &o) const { return !(*this == o); }
};

// The scales offered, in 1-2-5 steps.
const std::vector<double> &mathScales();

// a op b per sample, over the shorter of the two. Where b is 0 a quotient
// repeats the previous one (0 at the start), so that the trace and the
// measurements stay finite.
std::vector<double> mathValues(const std::vector<double> &a, const std::vector<double> &b, MathOperation op);

} // namespace processing
