// SPDX-License-Identifier: GPL-3.0-or-later
//
// Analog to logic conversion for the protocol decoders.

#include "processing/logic.h"

#include <cstdio>
#include <string>

using namespace processing;

namespace {

int failures = 0;

void check(bool ok, const std::string &what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        failures++;
    }
}

} // namespace

int main()
{
    // Threshold 1.5 V, hysteresis 0.4 V: high above 1.7, low below 1.3.
    auto bits = toLogic({0.0, 1.6, 1.8, 1.4, 1.6, 1.2, 1.4, 3.0}, 1.5, 0.4);
    check(bits == std::vector<uint8_t>{0, 0, 1, 1, 1, 0, 0, 1}, "states change only beyond the hysteresis");
    check(toLogic({1.6, 1.6}, 1.5, 0.4) == std::vector<uint8_t>{1, 1}, "the first sample against the threshold");
    check(toLogic({1.4, 1.6}, 1.5, 0.4) == std::vector<uint8_t>{0, 0}, "low start stays low inside the band");
    check(toLogic({}, 1.5, 0.4).empty(), "no samples");

    // Noise of one code around the threshold makes no edges.
    std::vector<double> noisy;
    for (int i = 0; i < 100; i++)
        noisy.push_back(1.5 + (i % 2 ? 0.03 : -0.03));
    auto quiet = toLogic(noisy, 1.5, 0.1);
    bool flat = true;
    for (auto b : quiet)
        flat = flat && b == quiet[0];
    check(flat, "noise inside the hysteresis gives a constant level");

    auto packed = packLogic({{1, 0, 1, 0}, {0, 0, 1, 1}, {1, 1, 1, 0}});
    check(packed == std::vector<uint8_t>{0b101, 0b100, 0b111, 0b010}, "bit n from channel n");
    check(packLogic({}).empty(), "no channels");

    if (failures)
        std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
