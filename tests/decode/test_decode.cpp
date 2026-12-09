// SPDX-License-Identifier: GPL-3.0-or-later
//
// Protocol decoding through libsigrokdecode on synthesised logic signals.

#include "decode/decoder.h"

#include <algorithm>
#include <cstdio>
#include <string>

using namespace decode;

namespace {

int failures = 0;

bool check(bool ok, const std::string &what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        failures++;
    }
    return ok;
}

// Logic samples of up to eight lines, bit n for line n, built segment by segment.
struct Signal {
    std::vector<uint8_t> samples;
    uint8_t state = 0xff; // idle high

    void hold(int count)
    {
        samples.insert(samples.end(), size_t(count), state);
    }
    void set(int line, bool high)
    {
        state = uint8_t(high ? state | (1 << line) : state & ~(1 << line));
    }
};

bool has(const Result &r, const std::string &text)
{
    return std::any_of(r.annotations.begin(), r.annotations.end(),
                       [&](const Annotation &a) { return a.text.find(text) != std::string::npos; });
}

std::string texts(const Result &r)
{
    std::string all;
    for (const auto &a : r.annotations)
        all += a.text + " | ";
    return all.substr(0, 400);
}

// UART 8N1 on line 0, bits samples per bit.
void uartByte(Signal &s, uint8_t byte, int bit)
{
    s.set(0, false);
    s.hold(bit);
    for (int i = 0; i < 8; i++) {
        s.set(0, (byte >> i) & 1);
        s.hold(bit);
    }
    s.set(0, true);
    s.hold(2 * bit);
}

// I2C: SCL line 0, SDA line 1, quarter = samples per quarter clock period.
void i2cBit(Signal &s, bool bit, int quarter)
{
    s.set(1, bit);
    s.hold(quarter);
    s.set(0, true);
    s.hold(2 * quarter);
    s.set(0, false);
    s.hold(quarter);
}

void i2cByte(Signal &s, uint8_t byte, int quarter)
{
    for (int i = 7; i >= 0; i--)
        i2cBit(s, (byte >> i) & 1, quarter);
    i2cBit(s, false, quarter); // ACK by the receiver
}

// 1-Wire at 1 MSa/s on line 0: reset with presence, then bytes LSB first.
void onewireReset(Signal &s)
{
    s.set(0, false);
    s.hold(500);
    s.set(0, true);
    s.hold(70);
    s.set(0, false); // presence pulse of a device
    s.hold(120);
    s.set(0, true);
    s.hold(300);
}

void onewireByte(Signal &s, uint8_t byte)
{
    for (int i = 0; i < 8; i++) {
        bool one = (byte >> i) & 1;
        s.set(0, false);
        s.hold(one ? 6 : 60);
        s.set(0, true);
        s.hold(one ? 64 : 10);
    }
}

} // namespace

int main()
{
    if (!check(initError().empty(), "libsigrokdecode starts: " + initError()))
        return 1;
    for (const char *id : {"uart", "i2c", "spi", "can", "onewire"})
        check(findProtocol(id) != nullptr, std::string("protocol ") + id + " loaded");
    const Protocol *uart = findProtocol("uart");
    if (uart) {
        bool rx = std::any_of(uart->channels.begin(), uart->channels.end(), [](const Channel &c) { return c.id == "rx"; });
        bool baud = std::any_of(uart->options.begin(), uart->options.end(),
                                [](const Option &o) { return o.id == "baudrate" && o.defaultValue == "115200"; });
        check(rx && baud && !uart->rows.empty(), "UART channels, options and rows from the decoder");
    }
    const Protocol *onewire = findProtocol("onewire");
    check(onewire && onewire->rows.size() >= 2, "1-Wire rows of both stacked decoders");

    // UART "Hi" at 9600 baud, 10 samples per bit.
    {
        Signal s;
        s.hold(50);
        uartByte(s, 'H', 10);
        uartByte(s, 'i', 10);
        s.hold(50);
        auto r = run("uart", {{"rx", 0}}, {{"baudrate", "9600"}}, s.samples, 96000);
        check(r.error.empty() && has(r, "48 'H'") && has(r, "69 'i'"),
              "UART bytes 48 69 with their characters: " + r.error + " " + texts(r));
        auto dec = run("uart", {{"rx", 0}}, {{"baudrate", "9600"}, {"format", "dec"}}, s.samples, 96000);
        check(dec.error.empty() && has(dec, "72") && !has(dec, "'"),
              "UART in decimal: no characters guessed from decimal digits: " + texts(dec));
        auto bad = run("uart", {{"rx", 0}}, {{"baudrate", "fast"}}, s.samples, 96000);
        check(!bad.error.empty() && bad.annotations.empty(), "an option that does not parse is refused: " + bad.error);
        auto rows = std::all_of(r.annotations.begin(), r.annotations.end(), [&](const Annotation &a) {
            return a.row >= 0 && a.row < int(uart->rows.size()) && a.end >= a.start && a.end <= s.samples.size();
        });
        check(rows, "annotation rows and sample ranges within bounds");
    }

    // I2C: write 0xA5 to address 0x50.
    {
        const int q = 5;
        Signal s;
        s.hold(20);
        s.set(1, false); // start: SDA falls while SCL is high
        s.hold(q);
        s.set(0, false);
        s.hold(q);
        i2cByte(s, 0x50 << 1, q);
        i2cByte(s, 0xA5, q);
        s.set(1, false); // stop: SDA rises while SCL is high
        s.hold(q);
        s.set(0, true);
        s.hold(q);
        s.set(1, true);
        s.hold(20);
        auto r = run("i2c", {{"scl", 0}, {"sda", 1}}, {}, s.samples, 2e6);
        check(r.error.empty() && has(r, "Start") && has(r, "50") && has(r, "A5") && has(r, "Stop"),
              "I2C address 50, data A5: " + r.error + " " + texts(r));
    }

    // SPI mode 0: CS (line 2) low, clock line 0, MOSI line 1, byte 0x3C MSB first.
    {
        Signal s;
        s.set(0, false);
        s.hold(10);
        s.set(2, false);
        s.hold(5);
        for (int i = 7; i >= 0; i--) {
            s.set(1, (0x3C >> i) & 1);
            s.hold(5);
            s.set(0, true);
            s.hold(5);
            s.set(0, false);
        }
        s.hold(5);
        s.set(2, true);
        s.hold(10);
        auto r = run("spi", {{"clk", 0}, {"mosi", 1}, {"cs", 2}}, {}, s.samples, 1e6);
        check(r.error.empty() && has(r, "3C '<'"), "SPI byte 3C with its character: " + r.error + " " + texts(r));
    }

    // 1-Wire: reset, presence, Skip ROM (0xCC) through both decoders.
    {
        Signal s;
        s.hold(100);
        onewireReset(s);
        onewireByte(s, 0xCC);
        s.hold(200);
        auto r = run("onewire", {{"owr", 0}}, {}, s.samples, 1e6);
        check(r.error.empty() && has(r, "Reset") && has(r, "Skip ROM"),
              "1-Wire reset and Skip ROM: " + r.error + " " + texts(r));
    }

    check(!run("i2c", {{"scl", 0}}, {}, {0xff, 0xff}, 1e6).error.empty(), "a missing required channel is an error");
    check(!run("nonesuch", {}, {}, {0xff}, 1e6).error.empty(), "an unknown protocol is an error");

    if (failures)
        std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
