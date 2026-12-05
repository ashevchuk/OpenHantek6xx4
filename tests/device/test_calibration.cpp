// SPDX-License-Identifier: GPL-3.0-or-later
//
// The calibration algorithm (ported from hantek6254-linux
// hantek6254/tests/test_calibration.py) and the EEPROM write path of Device
// against a fake device.

#include <h6xx4/calibration.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <unistd.h>

using namespace h6xx4;
namespace cal = h6xx4::calibration;

namespace {

int failures = 0;

void check(bool ok, const std::string &what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        failures++;
    }
}

template <typename E>
bool throws(const std::function<void()> &f)
{
    try {
        f();
    } catch (const E &) {
        return true;
    }
    return false;
}

// Grounded input: the code rises linearly with the DAC value, rounded to raw
// ADC steps of 1.28 codes, clipped at 0 and 255, without noise.
struct StepInput {
    double dac0, dac255;
    int calls = 0;

    double operator()(int dac)
    {
        calls++;
        constexpr double RAW_STEP = 256.0 / 200;
        double code = (dac - dac0) / (dac255 - dac0) * 255;
        double stepped = std::nearbyint(code / RAW_STEP) * RAW_STEP;
        return std::min(std::max(stepped, 0.0), 255.0);
    }
};

void test_fit()
{
    cal::Line line = cal::fit_line({{0, 1.0}, {10, 21.0}, {20, 41.0}});
    check(std::fabs(line.offset - 1.0) < 1e-9 && std::fabs(line.slope - 2.0) < 1e-9, "line through exact points");
    check(throws<CalibrationError>([] { cal::fit_line({{5, 1.0}, {5, 2.0}}); }), "one distinct DAC value");
}

void test_point_precision()
{
    for (auto [dac0, dac255] : {std::pair{13943.0, 45311.0}, {15483.4, 43723.9}, {14787.7, 44514.2}}) {
        StepInput input{dac0, dac255};
        cal::DacPair got = cal::calibrate_point(std::ref(input));
        double codes_per_dac = 255 / (dac255 - dac0);
        double mid_error = ((got.code0 + got.code255) / 2.0 - (dac0 + dac255) / 2) * codes_per_dac;
        check(std::fabs(mid_error) < 0.1, "point within a tenth of a code despite the steps");
        check(input.calls < 60, "measurements per point");
    }
}

void test_point_errors()
{
    check(throws<CalibrationError>([] { cal::calibrate_point([](int) { return 255.0; }); }), "clipped trace");
    check(throws<CalibrationError>([] {
              cal::calibrate_point([](int dac) { return 255.0 - (dac - 10000) / 200.0; });
          }),
          "falling code");
}

void test_table()
{
    // SDK: ch * 144 + vdiv ordinal * 12 + (0 up to 200 ns, 2 at 500 ns, 4 above)
    check(cal::table_index(0, 5, 6) == 60, "index CH1 100mV 200ns");
    check(cal::table_index(1, 8, 7) == 144 + 96 + 2, "index CH2 1V 500ns");
    check(cal::table_index(3, 11, 8) == 432 + 132 + 4, "index CH4 10V 1us");
    for (int tb : cal::TIMEBASE_STEPS) {
        int mode = sampling_mode(0b0001, tb);
        check(cal::column(tb) == (mode == 4 ? 4 : mode == 2 ? 2 : 0), "column matches the capture's column");
    }

    OffsetTable stored;
    stored.fill(1000);
    stored.back() = 0;
    OffsetTable values = cal::store(stored, {{{2, 8, 7}, {20000, 30000}}});
    int i = cal::table_index(2, 8, 7);
    check(values[i] == 20005 && values[i + 1] == 30005, "store adds the SDK bias");
    check(values.back() == CAL_OFFSET_VALID, "store marks the table valid");
    int changed = 0;
    for (size_t k = 0; k + 1 < values.size(); k++)
        changed += values[k] != stored[k];
    check(changed == 2, "store changes only the point");

    OffsetTable seq;
    for (size_t k = 0; k < seq.size(); k++)
        seq[k] = static_cast<uint16_t>(k);
    auto image = cal::encode_image(seq);
    check(image.size() == OFFSET_IMAGE_LEN && cal::decode_image(image) == seq, "image round trip");
    check(throws<CalibrationError>([] { cal::decode_image(std::vector<uint8_t>(10)); }), "short image");

    std::map<cal::Point, cal::DacPair> all;
    for (int ch = 0; ch < CHANNELS; ch++)
        for (int v : cal::VDIV_ROWS)
            for (int t : cal::TIMEBASE_STEPS)
                all[{ch, v, t}] = {20000, 30000};
    values = cal::store(stored, all);
    changed = 0;
    for (size_t k = 0; k + 1 < values.size(); k++)
        changed += values[k] != stored[k];
    check(changed == 72, "full run changes 72 values like the vendor calibration");
}

// A device whose EEPROM offset table can be read and written; everything
// else answers zeros. corrupt_write stores a different image than sent.
class FakeEeprom : public Transport {
public:
    std::vector<uint8_t> offsets = std::vector<uint8_t>(OFFSET_IMAGE_LEN, 0x11);
    bool corrupt_write = false;
    int writes = 0;

    void control_out(uint8_t request, uint16_t value, const std::vector<uint8_t> &data) override
    {
        if (request == 0xa2 && value == 0x1600) {
            writes++;
            offsets = data;
            if (corrupt_write)
                offsets[0] ^= 1;
        }
    }
    std::vector<uint8_t> control_in(uint8_t request, uint16_t value, uint16_t length) override
    {
        if (request == 0xa2 && value == 0x1600)
            return offsets;
        return std::vector<uint8_t>(length, 0);
    }
    void bulk_out(const std::vector<uint8_t> &) override {}
    std::vector<uint8_t> bulk_in(size_t) override { return std::vector<uint8_t>(512, 0); }
};

std::vector<uint8_t> read_file(const std::filesystem::path &p)
{
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void test_write(const std::filesystem::path &dir)
{
    OffsetTable table;
    table.fill(30000);
    table.back() = CAL_OFFSET_VALID;
    const auto image = cal::encode_image(table);

    {
        auto owned = std::make_unique<FakeEeprom>();
        FakeEeprom *eeprom = owned.get();
        const auto original = eeprom->offsets;
        Device device(std::move(owned), [](std::chrono::milliseconds) {});
        auto backup = dir / "ok.bin";
        device.write_offset_image(image, backup);
        check(eeprom->offsets == image, "image written");
        check(read_file(backup) == original, "backup holds the previous image");
        check(device.stored_offsets() == table && device.offsets_calibrated(), "device tables updated");
        check(throws<std::invalid_argument>([&] { device.write_offset_image(image, backup); }),
              "existing backup is not overwritten");
        check(eeprom->writes == 1, "no write without a new backup");
    }
    {
        auto owned = std::make_unique<FakeEeprom>();
        FakeEeprom *eeprom = owned.get();
        Device device(std::move(owned), [](std::chrono::milliseconds) {});
        auto no_marker = image;
        no_marker[OFFSET_IMAGE_LEN - 1] = 0;
        check(throws<std::invalid_argument>([&] { device.write_offset_image(no_marker, dir / "a.bin"); }),
              "image without the marker refused");
        check(throws<std::invalid_argument>([&] {
                  device.write_offset_image(std::vector<uint8_t>(100, 0), dir / "b.bin");
              }),
              "short image refused");
        check(eeprom->writes == 0 && !std::filesystem::exists(dir / "a.bin"), "refusals write nothing");
    }
    {
        auto owned = std::make_unique<FakeEeprom>();
        FakeEeprom *eeprom = owned.get();
        eeprom->corrupt_write = true;
        Device device(std::move(owned), [](std::chrono::milliseconds) {});
        check(throws<UsbError>([&] { device.write_offset_image(image, dir / "bad.bin"); }),
              "read-back mismatch reported");
        check(std::filesystem::exists(dir / "bad.bin"), "backup kept after a failed write");
    }
}

// A calibrated table of 36 points with a span of 28000 (110 DAC values per
// screen code) and results equal to it.
void test_plausibility()
{
    OffsetTable stored{};
    std::map<cal::Point, cal::DacPair> results;
    for (int ch = 0; ch < 4; ch++)
        for (int vdiv : cal::VDIV_ROWS)
            for (int tb : cal::TIMEBASE_STEPS) {
                cal::DacPair dac{20000 + 100 * ch, 48000 + 100 * ch};
                int i = cal::table_index(ch, vdiv, tb);
                stored[i] = uint16_t(dac.code0 + cal::STORE_BIAS);
                stored[i + 1] = uint16_t(dac.code255 + cal::STORE_BIAS);
                results[{ch, vdiv, tb}] = dac;
            }
    check(cal::implausible(results, stored, true).empty(), "results equal to the stored table are plausible");

    auto shifted = results;
    shifted[{1, 8, 7}].code0 += 110; // one screen code
    shifted[{1, 8, 7}].code255 += 110;
    check(cal::implausible(shifted, stored, true).empty(), "a shift of one code is plausible");

    shifted[{1, 8, 7}].code0 += 1100; // eleven codes
    shifted[{1, 8, 7}].code255 += 1100;
    auto problems = cal::implausible(shifted, stored, true);
    check(problems.size() == 1 && problems[0].find("CH2 1V/div 500ns/div: shifted") == 0,
          "a shift of eleven codes is refused: " + (problems.empty() ? std::string() : problems[0]));
    check(cal::implausible(shifted, stored, false).empty(), "shifts are not checked against an uncalibrated table");

    auto wider = results;
    wider[{3, 11, 8}].code255 += 2000; // span +7 %
    check(cal::implausible(wider, stored, true).size() == 1, "a span 7 % wider than stored is refused");
    check(cal::implausible(wider, stored, false).empty(), "a span 7 % off the others is accepted");

    auto broken = results;
    broken[{0, 5, 6}].code255 = broken[{0, 5, 6}].code0 + 20000; // span -29 %
    check(cal::implausible(broken, stored, false).size() == 1, "a span far from the others is refused");
}

} // namespace

int main()
{
    auto dir = std::filesystem::temp_directory_path() / ("h6xx4-test-calibration-" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir);

    test_fit();
    test_point_precision();
    test_point_errors();
    test_table();
    test_plausibility();
    test_write(dir);

    std::filesystem::remove_all(dir);
    std::printf("calibration tests: %d failures\n", failures);
    return failures ? 1 : 0;
}
