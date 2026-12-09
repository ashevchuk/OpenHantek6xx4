// SPDX-License-Identifier: GPL-3.0-or-later

#include "settingsstore.h"

#include <QSettings>
#include <QTemporaryDir>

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
    QTemporaryDir dir;
    QSettings store(dir.filePath("test.ini"), QSettings::IniFormat);

    GeneratorSettings fresh = loadGeneratorSettings(store);
    check(!fresh.output && fresh.frequency == GeneratorSettings{}.frequency, "empty store gives the defaults");

    GeneratorSettings s;
    s.output = true;
    s.shape.kind = h6xx4::dds::ShapeKind::Trapezoid;
    s.shape.phase = 0.25;
    s.shape.rise = 0.1;
    s.shape.high = 0.3;
    s.shape.fall = 0.15;
    s.shape.exponent_rise = false;
    s.frequency = 12345.5;
    s.amplitude = 2.5;
    s.offset = -0.75;
    s.burst = true;
    s.cycles = 7;
    s.modulation = Modulation::FM;
    s.fm_deviation = 2000;
    s.mod_frequency = 400;
    s.mod_source = 2;
    s.sweep = true;
    s.sweep_start = 50;
    s.sweep_stop = 5000;
    s.sweep_steps = 9;
    s.sweep_step_ms = 120;
    s.sweep_log = true;
    saveGeneratorSettings(store, s);
    GeneratorSettings r = loadGeneratorSettings(store);
    check(!r.output, "the output is loaded switched off");
    check(r.shape.kind == s.shape.kind && r.shape.phase == s.shape.phase && r.shape.rise == s.shape.rise
              && r.shape.high == s.shape.high && r.shape.fall == s.shape.fall && !r.shape.exponent_rise,
          "shape round trip");
    check(r.frequency == s.frequency && r.amplitude == s.amplitude && r.offset == s.offset && r.burst && r.cycles == 7,
          "carrier round trip");
    check(r.modulation == Modulation::FM && r.fm_deviation == 2000 && r.mod_frequency == 400 && r.mod_source == 2,
          "modulation round trip");
    check(r.sweep && r.sweep_start == 50 && r.sweep_stop == 5000 && r.sweep_steps == 9 && r.sweep_step_ms == 120
              && r.sweep_log,
          "sweep round trip");

    s.mode = GeneratorMode::Arbitrary;
    saveGeneratorSettings(store, s);
    check(loadGeneratorSettings(store).mode == GeneratorMode::Shape, "the arbitrary mode is not restored");

    s.mode = GeneratorMode::Shape;
    s.amplitude = 9;
    saveGeneratorSettings(store, s);
    check(loadGeneratorSettings(store).amplitude == GeneratorSettings{}.amplitude, "invalid settings fall back");

    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
