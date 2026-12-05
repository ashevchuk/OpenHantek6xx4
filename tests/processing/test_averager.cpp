// SPDX-License-Identifier: GPL-3.0-or-later

#include "processing/averager.h"

#include <cstdio>
#include <cstdlib>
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

h6xx4::Frame flat(uint8_t code, size_t n = 8)
{
    h6xx4::Frame f;
    f.codes[2].assign(n, code);
    return f;
}

} // namespace

int main()
{
    Averager a;
    // The plain mean of the first frames, then a weight of 1/count.
    a.add(flat(100), 4);
    a.add(flat(104), 4);
    a.add(flat(108), 4);
    auto f = a.add(flat(112), 4);
    check(f.codes[2][0] == 106 && f.codes[2][7] == 106, "mean of four frames");
    check(f.codes[0].empty(), "disabled channels stay empty");
    f = a.add(flat(120), 4);
    check(f.codes[2][0] == 110, "fifth frame weighted 1/4: 106 + 14/4 = 109.5");

    // A new count or record length starts afresh.
    f = a.add(flat(50), 8);
    check(f.codes[2][0] == 50, "new count restarts");
    f = a.add(flat(60, 16), 8);
    check(f.codes[2].size() == 16 && f.codes[2][0] == 60, "new record length restarts");
    a.reset();
    f = a.add(flat(70, 16), 8);
    check(f.codes[2][0] == 70, "reset restarts");

    // Noise of +-3 codes around 128 shrinks to the nearest codes.
    Averager n;
    std::srand(1);
    int worst = 0;
    for (int frame = 0; frame < 200; frame++) {
        h6xx4::Frame g;
        g.codes[0].resize(1000);
        for (auto &c : g.codes[0])
            c = uint8_t(128 + std::rand() % 7 - 3);
        auto out = n.add(g, 64);
        if (frame >= 150)
            for (auto c : out.codes[0])
                worst = std::max(worst, std::abs(int(c) - 128));
    }
    check(worst <= 1, "averaged noise within one code: " + std::to_string(worst));

    if (failures == 0)
        std::printf("ok\n");
    return failures ? 1 : 0;
}
