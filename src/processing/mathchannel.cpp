// SPDX-License-Identifier: GPL-3.0-or-later

#include "mathchannel.h"

#include <algorithm>

namespace processing {

const char *mathOperationName(MathOperation op)
{
    static const char *const names[MATH_OPERATION_COUNT] = {"add", "subtract", "multiply", "divide"};
    return names[static_cast<int>(op)];
}

const char *mathOperationSymbol(MathOperation op)
{
    static const char *const symbols[MATH_OPERATION_COUNT] = {"+", "−", "×", "÷"};
    return symbols[static_cast<int>(op)];
}

const char *mathUnit(MathOperation op)
{
    static const char *const units[MATH_OPERATION_COUNT] = {"V", "V", "V²", ""};
    return units[static_cast<int>(op)];
}

const std::vector<double> &mathScales()
{
    static const std::vector<double> scales = [] {
        std::vector<double> s;
        for (double decade = 1e-3; decade < 1e3 * 1.5; decade *= 10)
            for (double step : {1.0, 2.0, 5.0})
                if (step * decade < 1e3 * 1.5)
                    s.push_back(step * decade);
        return s;
    }();
    return scales;
}

std::vector<double> mathValues(const std::vector<double> &a, const std::vector<double> &b, MathOperation op)
{
    std::vector<double> out(std::min(a.size(), b.size()));
    double previous = 0;
    for (size_t i = 0; i < out.size(); i++) {
        switch (op) {
        case MathOperation::Add:
            out[i] = a[i] + b[i];
            break;
        case MathOperation::Subtract:
            out[i] = a[i] - b[i];
            break;
        case MathOperation::Multiply:
            out[i] = a[i] * b[i];
            break;
        case MathOperation::Divide:
            out[i] = b[i] != 0 ? a[i] / b[i] : previous;
            previous = out[i];
            break;
        }
    }
    return out;
}

} // namespace processing
