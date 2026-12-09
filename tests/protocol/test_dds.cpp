// SPDX-License-Identifier: GPL-3.0-or-later
//
// Checks the generator encoding against tests/data/dds_cases.txt: commands
// recorded from the vendor's Scope.exe and values of the hardware-checked
// Python tool, written by tests/tools/gen_dds.py.

#include <h6xx4/dds.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace h6xx4;

namespace {

int failures = 0;

void check(bool ok, const std::string &what)
{
    if (!ok) {
        failures++;
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    }
}

std::string hex(const dds::Packet &p)
{
    std::string out;
    char byte[3];
    for (uint8_t b : p) {
        std::snprintf(byte, sizeof(byte), "%02x", b);
        out += byte;
    }
    return out;
}

std::string hexes(const dds::Packets &ps)
{
    std::string out;
    for (const auto &p : ps)
        out += (out.empty() ? "" : " ") + hex(p);
    return out;
}

std::string rest(std::istringstream &in)
{
    std::string eq, value;
    in >> eq;
    std::getline(in, value);
    return value.substr(value.find_first_not_of(' '));
}

template <typename F>
bool throws(F f)
{
    try {
        f();
    } catch (const std::invalid_argument &) {
        return true;
    }
    return false;
}

void run_case(const std::string &line)
{
    std::istringstream in(line);
    std::string kind;
    in >> kind;
    if (kind == "K") {
        std::vector<uint16_t> words(4);
        for (auto &w : words)
            in >> w;
        double expected = std::stod(rest(in));
        check(dds::calibration(words) == static_cast<float>(expected), line.substr(0, 60));
    } else if (kind == "C") {
        dds::Carrier c;
        std::string fm;
        double cal;
        in >> c.frequency >> c.amplitude_mv >> c.offset_mv >> c.cycles >> c.am_depth >> fm >> cal;
        if (fm != "-")
            c.fm_index = std::stod(fm);
        check(hex(dds::cmd_carrier(c, static_cast<float>(cal))) == rest(in), line.substr(0, 70));
    } else if (kind == "M") {
        int flags, source;
        in >> flags >> source;
        check(hex(dds::cmd_mode(flags, source)) == rest(in), line);
    } else if (kind == "T") {
        int flags;
        in >> flags;
        check(hexes(dds::trigger_sequence(flags)) == rest(in), line);
    } else if (kind == "O") {
        int on;
        in >> on;
        check(hex(dds::cmd_output(on)) == rest(in), line);
    } else if (kind == "F") {
        double f;
        in >> f;
        check(hex(dds::cmd_modulation_frequency(f)) == rest(in), line);
    } else if (kind == "X") {
        double offset, cal;
        in >> offset >> cal;
        check(std::to_string(dds::offset_command_mv(offset, static_cast<float>(cal))) == rest(in), line);
    } else if (kind == "A") {
        double f;
        in >> f;
        auto c = dds::arb_clock(f);
        check(std::to_string(c.divider) + " " + std::to_string(c.points) + " " + std::to_string(c.periods) == rest(in),
              line);
    } else if (kind == "Q") {
        double f, cal;
        size_t n;
        in >> f >> cal >> n;
        std::vector<double> values(n);
        for (auto &v : values)
            in >> v;
        check(hexes(dds::arb_sequence(values, f, static_cast<float>(cal))) == rest(in), line.substr(0, 40));
    } else if (kind == "W") {
        std::string name;
        dds::Shape s;
        int exp_rise, tolerance;
        in >> name >> s.phase >> s.duty >> s.rise >> s.high >> s.fall >> exp_rise >> tolerance;
        s.kind = *dds::shape_from_name(name);
        s.exponent_rise = exp_rise;
        std::istringstream codes(rest(in));
        std::mt19937 rng(1);
        auto got = dds::shape_codes(s, rng);
        int worst = 0, n = 0, expected;
        while (codes >> expected) {
            worst = std::max(worst, std::abs(got.at(n) - expected));
            n++;
        }
        check(n == dds::WAVE_POINTS && worst <= tolerance,
              line.substr(0, 60) + " worst " + std::to_string(worst) + " over " + std::to_string(n));
    } else if (kind == "S") {
        double start, stop;
        int steps, log;
        in >> start >> stop >> steps >> log;
        auto got = dds::sweep_frequencies(start, stop, steps, log);
        std::istringstream freqs(rest(in));
        double expected;
        size_t n = 0;
        bool ok = true;
        while (freqs >> expected)
            ok = ok && n < got.size() && std::abs(got[n++] - expected) <= 1e-9 * std::abs(expected);
        check(ok && n == got.size(), line.substr(0, 40));
    } else {
        check(false, "unknown case " + kind);
    }
}

void structural_checks()
{
    std::mt19937 rng(2);
    for (auto k : {dds::ShapeKind::Noise, dds::ShapeKind::Gauss}) {
        auto codes = dds::shape_codes({k}, rng);
        auto [lo, hi] = std::minmax_element(codes.begin(), codes.end());
        check(*lo < 200 && *hi > 3900, std::string("random shape span: ") + dds::shape_name(k));
    }
    check(dds::code(1.0) == 1 && dds::code(0.0) == 2048 && dds::code(-1.0) == 4095, "code scale");
    check(throws([] { dds::cmd_mode(dds::FLAG_DDS | dds::FLAG_AM | dds::FLAG_FM); }), "AM and FM exclusive");
    check(throws([] {
              dds::Carrier c;
              c.fm_index = 32.0;
              dds::cmd_carrier(c, 1.0f);
          }),
          "FM index limit");
    check(throws([] {
              dds::Carrier c;
              c.frequency = -1;
              dds::cmd_carrier(c, 1.0f);
          }),
          "negative frequency");
    dds::Shape bad_square{dds::ShapeKind::Square};
    bad_square.duty = 1.0;
    dds::Shape bad_trapezoid{dds::ShapeKind::Trapezoid};
    bad_trapezoid.rise = 0.5;
    check(throws([&] { dds::check_shape(bad_square); }) && throws([&] { dds::check_shape(bad_trapezoid); }),
          "shape checks");
    auto seq = dds::start_sequence(dds::FLAG_DDS | dds::FLAG_AM, dds::shape_codes({}, rng), dds::Carrier{}, 1.0f, 0,
                                   100.0);
    check(seq.size() == 1 + 1 + 17 + 3 && seq.front()[0] == 0x34 && seq[seq.size() - 3][0] == 0x31
              && seq[seq.size() - 2][0] == 0x35 && seq.back()[0] == 0x30,
          "start sequence order");
    check(dds::resample({0.0, 1.0}, 4, 1) == std::vector<double>{0.0, 0.5, 1.0, 0.5}, "resample");
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s dds_cases.txt\n", argv[0]);
        return 2;
    }
    std::ifstream file(argv[1]);
    if (!file) {
        std::fprintf(stderr, "cannot open %s\n", argv[1]);
        return 2;
    }
    int cases = 0;
    for (std::string line; std::getline(file, line);) {
        if (line.empty())
            continue;
        run_case(line);
        cases++;
    }
    structural_checks();
    if (cases < 80) {
        std::fprintf(stderr, "only %d cases read from %s\n", cases, argv[1]);
        return 1;
    }
    std::printf("%d cases, %d failures\n", cases, failures);
    return failures ? 1 : 0;
}
