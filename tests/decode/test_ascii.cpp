// SPDX-License-Identifier: GPL-3.0-or-later

#include "decode/ascii.h"

#include <cstdio>
#include <string>

using decode::withAscii;

namespace {

int failures = 0;

void expect(const std::string &in, const std::string &out)
{
    std::string got = withAscii(in);
    if (got != out) {
        std::printf("FAIL: \"%s\" -> \"%s\", expected \"%s\"\n", in.c_str(), got.c_str(), out.c_str());
        failures++;
    }
}

} // namespace

int main()
{
    expect("55", "55 'U'");
    expect("Data write: 41", "Data write: 41 'A'");
    expect("DW: 7e", "DW: 7e '~'");
    expect("Data byte 0: 0x20", "Data byte 0: 0x20 ' '");
    expect("0A", "0A");    // not printable
    expect("7F", "7F");    // DEL
    expect("A5", "A5");    // beyond ASCII
    expect("555", "555");  // not one byte
    expect("041", "041");  // not one byte, though 0x41 would print
    expect("U", "U");      // already a character
    expect("5G", "5G");
    expect("", "");
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
