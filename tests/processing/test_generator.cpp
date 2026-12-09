// SPDX-License-Identifier: GPL-3.0-or-later

#include "processing/generator.h"
#include "processing/traces.h"

#include <cstdio>
#include <string>

using namespace processing;
namespace dds = h6xx4::dds;

namespace {

int failures = 0;
constexpr float CAL = 941.0f / 1024.0f; // the tested unit

void check(bool ok, const std::string &what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        failures++;
    }
}

std::vector<uint8_t> codes(const dds::Packets &ps)
{
    std::vector<uint8_t> out;
    for (const auto &p : ps)
        out.push_back(p[0]);
    return out;
}

dds::Packets apply(const std::optional<GeneratorSettings> &from, const GeneratorSettings &to,
                   const ArbitraryWave &arb = {}, bool arbChanged = false)
{
    std::mt19937 rng(1);
    return applyPackets(from, to, arb, arbChanged, CAL, rng);
}

void test_errors()
{
    GeneratorSettings s;
    ArbitraryWave none;
    check(generatorError(s, none).empty(), "defaults are valid");
    auto bad = [&](auto edit, const char *what) {
        GeneratorSettings t = s;
        edit(t);
        check(!generatorError(t, none).empty(), what);
    };
    bad([](auto &t) { t.amplitude = 3.6; }, "amplitude limit");
    bad([](auto &t) { t.offset = -3.6; }, "offset limit");
    bad([](auto &t) { t.frequency = 0; }, "zero frequency");
    bad([](auto &t) { t.frequency = 80e6; }, "frequency limit");
    bad([](auto &t) { t.burst = true; t.cycles = 0; }, "burst cycles");
    bad([](auto &t) { t.modulation = Modulation::AM; t.am_depth = 1.5; }, "AM depth");
    bad([](auto &t) { t.modulation = Modulation::FM; t.fm_deviation = 3200; t.mod_frequency = 100; }, "FM index");
    bad([](auto &t) { t.shape.kind = dds::ShapeKind::Square; t.shape.duty = 0; }, "duty");
    bad([](auto &t) { t.mode = GeneratorMode::Arbitrary; }, "arbitrary without a waveform");
    bad([](auto &t) { t.sweep = true; t.sweep_steps = 0; }, "sweep steps");
    GeneratorSettings fm = s;
    fm.modulation = Modulation::FM;
    fm.fm_deviation = 3000;
    fm.mod_frequency = 100;
    check(generatorError(fm, none).empty(), "FM index 30 is valid");
}

void test_flags_and_carrier()
{
    GeneratorSettings s;
    check(generatorFlags(s) == dds::FLAG_DDS, "plain flags");
    s.burst = true;
    s.modulation = Modulation::FM;
    s.mod_source = 1;
    check(generatorFlags(s) == (dds::FLAG_DDS | dds::FLAG_BURST | dds::FLAG_FM | dds::FLAG_EXTERNAL), "all flags");
    s.mode = GeneratorMode::Arbitrary;
    check(generatorFlags(s) == dds::ARBITRARY_MODE, "arbitrary flags");

    GeneratorSettings c;
    c.amplitude = 2.0;
    c.offset = 1.0;
    c.burst = true;
    c.cycles = 3;
    auto carrier = generatorCarrier(c, CAL, 5000);
    check(carrier.frequency == 5000 && carrier.amplitude_mv == 2000 && carrier.cycles == 3, "carrier fields");
    check(carrier.offset_mv == 919, "offset corrected by the calibration");
    check(carrier.am_depth == dds::DEFAULT_AM_DEPTH && !carrier.fm_index, "unmodulated carrier");
    c.burst = false;
    c.modulation = Modulation::FM;
    c.fm_deviation = 3000;
    c.mod_frequency = 100;
    carrier = generatorCarrier(c, CAL, 5000);
    check(carrier.cycles == 0 && carrier.fm_index && *carrier.fm_index == 30.0, "FM carrier");
}

void test_transitions()
{
    GeneratorSettings off;
    GeneratorSettings on = off;
    on.output = true;

    check(codes(apply({}, off)) == std::vector<uint8_t>{0x30}, "unknown state to off sends off");
    check(apply(off, off).empty(), "off stays off silently");
    auto start = apply({}, on);
    check(start.size() == 1 + 1 + 17 + 1 + 1 && start.front()[0] == 0x34 && start[start.size() - 2][0] == 0x35
              && start.back() == dds::cmd_output(true),
          "switching on sends the whole sequence");
    check(apply(off, on).size() == start.size(), "off to on sends the whole sequence");
    check(codes(apply(on, off)) == std::vector<uint8_t>{0x30} && apply(on, off)[0] == dds::cmd_output(false),
          "on to off sends off");

    GeneratorSettings faster = on;
    faster.frequency = 2000;
    auto f = apply(on, faster);
    check(f.size() == 1 && f[0] == dds::cmd_carrier(generatorCarrier(faster, CAL, 2000), CAL),
          "frequency change sends only the carrier");
    GeneratorSettings louder = on;
    louder.amplitude = 2;
    louder.offset = 0.5;
    check(codes(apply(on, louder)) == std::vector<uint8_t>{0x35}, "amplitude and offset send only the carrier");

    GeneratorSettings sineDuty = on;
    sineDuty.shape.duty = 0.3;
    check(apply(on, sineDuty).empty(), "duty of a sine changes nothing");
    GeneratorSettings square = on;
    square.shape.kind = dds::ShapeKind::Square;
    GeneratorSettings squareDuty = square;
    squareDuty.shape.duty = 0.3;
    check(apply(square, squareDuty).size() == start.size(), "duty of a square resends the wave");
    GeneratorSettings shifted = on;
    shifted.shape.phase = 0.25;
    check(apply(on, shifted).size() == start.size(), "phase resends the wave");

    GeneratorSettings burst = on;
    burst.burst = true;
    burst.cycles = 5;
    auto b = apply(on, burst);
    check(b.front() == dds::cmd_mode(dds::FLAG_DDS | dds::FLAG_BURST), "burst changes the mode");

    GeneratorSettings am = on;
    am.modulation = Modulation::AM;
    am.am_depth = 0.8;
    auto a = apply(on, am);
    check(a.size() == start.size() + 1 && a[a.size() - 3] == dds::cmd_modulation_frequency(100),
          "AM sends the modulation frequency");
    GeneratorSettings amSlower = am;
    amSlower.mod_frequency = 50;
    check(apply(am, amSlower) == dds::Packets{dds::cmd_modulation_frequency(50)},
          "modulation frequency change sends only that");
    GeneratorSettings amExternal = am;
    amExternal.mod_source = 2;
    auto e = apply(am, amExternal);
    check(e.front() == dds::cmd_mode(dds::FLAG_DDS | dds::FLAG_AM | dds::FLAG_EXTERNAL, 2)
              && codes(e)[e.size() - 2] == 0x35 && codes(e)[e.size() - 3] != 0x31,
          "external modulation: source channel, no modulation frequency");

    ArbitraryWave arb{{0.0, 1.0, 0.0, -1.0}, "test"};
    GeneratorSettings arbOn = on;
    arbOn.mode = GeneratorMode::Arbitrary;
    auto r = apply(on, arbOn, arb);
    check(r == dds::arb_sequence(arb.values, arbOn.frequency, CAL), "arbitrary mode sends its sequence");
    check(apply(arbOn, arbOn, arb).empty(), "unchanged arbitrary waveform sends nothing");
    check(!apply(arbOn, arbOn, arb, true).empty(), "a new arbitrary waveform is sent");
    GeneratorSettings back = arbOn;
    back.mode = GeneratorMode::Shape;
    check(apply(arbOn, back).size() == start.size(), "back from arbitrary sends the whole sequence");
}

void test_arbitrary_values()
{
    auto v = arbitraryValues({0.0, 1.75, -3.5, 7.0});
    check(v == std::vector<double>{0.0, 0.5, -1.0, 1.0}, "volts to full scale, clipped");
}

void test_parse_waveform()
{
    std::string error;
    auto v = parseWaveform("# triangle\n-1, -0.5 0\n0.5\t1 # end\n\n", error);
    check(error.empty() && v == std::vector<double>{-1, -0.5, 0, 0.5, 1}, "separators and comments");
    check(parseWaveform("0.1 x2\n", error).empty() && error.find("line 1") != std::string::npos, "not a number");
    check(parseWaveform("0\n1.5\n", error).empty() && error.find("line 2") != std::string::npos, "out of range");
    check(parseWaveform("# nothing\n", error).empty() && error == "no samples", "empty");
    check(parseWaveform("nan\n", error).empty(), "NaN rejected");
}

void test_samples_between()
{
    h6xx4::Frame f;
    f.settings.mask = 1;
    f.settings.depth = 4096;
    f.settings.trigger_position = 50;
    f.sample_rate = 1e6;
    f.codes[0].assign(4096, 128);
    ScreenWindow w{100, 0.5, false};
    auto screen = screenRange(f, 0, w);
    auto inside = samplesBetween(f, 4096, w, -5, 5);
    check(inside.first == screen.first + 1 && inside.second == screen.second - 1,
          "between the edges: the samples on screen without the ones beyond");
    check(samplesBetween(f, 4096, w, 1, -1) == samplesBetween(f, 4096, w, -1, 1), "order of the markers");
    auto two = samplesBetween(f, 4096, w, -1, 1);
    check(two.second - two.first == 200 || two.second - two.first == 199, "two divisions of 100 samples");
    auto clipped = samplesBetween(f, 4096, w, -100, 100);
    check(clipped.first == 0 && clipped.second == 4095, "clipped to the record");
}

} // namespace

int main()
{
    test_errors();
    test_flags_and_carrier();
    test_transitions();
    test_arbitrary_values();
    test_samples_between();
    test_parse_waveform();
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
