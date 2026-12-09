// SPDX-License-Identifier: GPL-3.0-or-later
//
// Command-line access to the device library for hardware tests. Options and
// CSV output follow hantek6254-linux/hantek6254/hantek6254.py, so captures
// of both tools can be compared directly.

#include <h6xx4/calibration.h>
#include <h6xx4/description.h>
#include <h6xx4/device.h>
#include <h6xx4/names.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace h6xx4;
using Clock = std::chrono::steady_clock;

namespace {

constexpr auto ROLL_POLL = std::chrono::microseconds(ROLL_INTERVAL_US);
// After relays and offset DACs change the input drifts for a few ms; the
// capture armed by configure() records that drift and is discarded.
constexpr auto FRONTEND_SETTLE = std::chrono::milliseconds(200);
constexpr int DEFAULT_DEPTH = 4096;

const char USAGE[] = R"(usage: h6xx4-cli <command> [options]
       h6xx4-cli --version

commands:
  info                     print device versions
  capture -o FILE          capture to CSV
  roll -o FILE --duration S
                           record continuously in roll mode to CSV
  calibrate -o FILE        zero-offset self-calibration into a table image
                           (inputs at 0 V); the EEPROM is not changed
  backup-calibration -o FILE
                           save the offset table image from the EEPROM
  write-calibration --image FILE [--backup FILE]
                           write a table image to the EEPROM; the current
                           image is saved first (default FILE.before-write.bin)

options (capture and roll; per-channel options take one value or four):
  --channels 1,2           enabled channels (default 1)
  --vdiv 1V                V/div at the scope input: 2mV .. 10V
  --probe 1                probe attenuation
  --coupling DC            DC, AC or GND
  --zero 128               screen code (0..255) of 0 V
  --timebase 1ms           time/div; capture 2ns .. 200ms, roll 500ms .. 1000s

capture only:
  --sweep auto             auto, normal or single
  --trigger-source 1       1 .. 4
  --trigger-level 0        volts at the probe tip
  --slope rising           rising or falling
  --position 50            percent of the record before the trigger
  --depth 4096             samples per channel, multiple of 512
  --sample-rate R          samples/s per channel instead of --timebase (<= 125e6)
  --bandwidth-limit off    on or off
  --peak-detect            keep the extremes between samples
  --count 1                number of captures (numbered files)
  --timeout 10             seconds to wait for each capture

calibrate only:
  --channels 1,2,3,4       channels to calibrate
  --base FILE              table image to start from (default: the EEPROM's)
  --timeout 5              seconds to wait for each capture
)";

struct Args {
    std::string command;
    std::map<std::string, std::string> options;
    bool peak_detect = false;

    std::string get(const std::string &key, const std::string &fallback) const
    {
        auto it = options.find(key);
        return it == options.end() ? fallback : it->second;
    }
    std::string require(const std::string &key) const
    {
        auto it = options.find(key);
        if (it == options.end())
            throw std::invalid_argument("--" + key + " is required");
        return it->second;
    }
};

Args parse_args(int argc, char **argv)
{
    if (argc < 2)
        throw std::invalid_argument("no command");
    Args a;
    a.command = argv[1];
    for (int i = 2; i < argc; i++) {
        std::string key = argv[i];
        if (key == "--peak-detect") {
            a.peak_detect = true;
            continue;
        }
        if (key == "-o")
            key = "--output";
        if (key.rfind("--", 0) != 0 || i + 1 >= argc)
            throw std::invalid_argument("bad option " + key);
        a.options[key.substr(2)] = argv[++i];
    }
    return a;
}

std::vector<std::string> split(const std::string &text)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t comma = text.find(',', start);
        out.push_back(text.substr(start, comma - start));
        if (comma == std::string::npos)
            return out;
        start = comma + 1;
    }
}

template <typename Convert>
auto per_channel(const std::string &text, const std::string &name, Convert convert)
{
    auto parts = split(text);
    if (parts.size() == 1)
        parts.assign(CHANNELS, parts[0]);
    if (parts.size() != CHANNELS)
        throw std::invalid_argument("--" + name + ": give one value or " + std::to_string(CHANNELS));
    std::array<decltype(convert(parts[0])), CHANNELS> out;
    for (int i = 0; i < CHANNELS; i++)
        out[i] = convert(parts[i]);
    return out;
}

template <size_t N>
uint8_t lookup(const std::array<std::string_view, N> &names, const std::string &value, const std::string &option)
{
    int i = name_index(names, value);
    if (i < 0)
        throw std::invalid_argument("--" + option + ": unknown value " + value);
    return static_cast<uint8_t>(i);
}

struct Setup {
    Settings s;
    std::array<float, CHANNELS> probe{};
    double trigger_volts = 0;
};

Setup channel_settings(const Args &a)
{
    Setup setup;
    Settings &s = setup.s;
    for (const auto &ch : split(a.get("channels", "1"))) {
        int n = std::stoi(ch);
        if (n < 1 || n > CHANNELS)
            throw std::invalid_argument("--channels: " + ch);
        s.mask |= static_cast<uint8_t>(1 << (n - 1));
    }
    s.vdiv = per_channel(a.get("vdiv", "1V"), "vdiv",
                         [](const std::string &v) { return lookup(VDIV_NAMES, v, "vdiv"); });
    s.coupling = per_channel(a.get("coupling", "DC"), "coupling",
                             [](const std::string &v) { return lookup(COUPLING_NAMES, v, "coupling"); });
    s.level = per_channel(a.get("zero", "128"), "zero", [](const std::string &v) {
        int code = std::stoi(v);
        if (code < 0 || code > 255)
            throw std::invalid_argument("--zero: " + v);
        return static_cast<uint8_t>(code);
    });
    setup.probe = per_channel(a.get("probe", "1"), "probe", [](const std::string &v) { return std::stof(v); });
    return setup;
}

// Screen code of a trigger level in volts; rounds half to even, as the
// Python tool's round() does.
uint8_t trigger_code(const Settings &s, const std::array<float, CHANNELS> &probe, double volts)
{
    int src = s.trigger_source;
    double code = std::nearbyint(s.level[src] + volts / volts_per_code(s.vdiv[src], probe[src]));
    if (code < 0 || code > 255)
        throw std::invalid_argument("trigger level is outside the screen of the trigger source");
    return static_cast<uint8_t>(code);
}

std::chrono::milliseconds seconds_option(const Args &a, const std::string &key, const std::string &fallback)
{
    double s = std::stod(a.get(key, fallback));
    if (s <= 0)
        throw std::invalid_argument("--" + key + " must be positive");
    return std::chrono::milliseconds(static_cast<long>(s * 1000));
}

std::string now_iso()
{
    std::time_t t = std::time(nullptr);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S%z", std::localtime(&t));
    return buf;
}

void write_header(std::FILE *f, const char *title, const Device &device, const Setup &setup, double rate,
                  const std::string &timebase, const std::vector<std::string> &extra)
{
    const Settings &s = setup.s;
    std::fprintf(f, "# Hantek 6254BD %s (h6xx4-cli)\n", title);
    std::fprintf(f, "# time: %s\n", now_iso().c_str());
    std::fprintf(f, "# device: fpga 0x%04x, pcb %s, serial %s\n", device.info().fpga_version,
                 device.info().pcb_version.c_str(), device.info().serial.c_str());
    std::fprintf(f, "# offset calibration: %s\n",
                 device.offsets_calibrated() ? "eeprom" : "UNCALIBRATED (sdk defaults)");
    std::fprintf(f, "# gain calibration: full EEPROM table (as vendor Windows software)\n");
    std::fprintf(f, "# sample rate: %g Sa/s per channel\n", rate);
    std::fprintf(f, "# timebase: %s\n", timebase.c_str());
    for (const auto &line : extra)
        std::fprintf(f, "# %s\n", line.c_str());
    for (int ch = 0; ch < CHANNELS; ch++)
        if ((s.mask >> ch) & 1)
            std::fprintf(f, "# CH%d: %s/div at the input, probe x%g, %s, zero code %u\n", ch + 1,
                         std::string(VDIV_NAMES[s.vdiv[ch]]).c_str(), setup.probe[ch],
                         std::string(COUPLING_NAMES[s.coupling[ch]]).c_str(), s.level[ch]);
}

void write_columns(std::FILE *f, uint8_t mask)
{
    std::fprintf(f, "time_s");
    for (int ch = 0; ch < CHANNELS; ch++)
        if ((mask >> ch) & 1)
            std::fprintf(f, ",ch%d_v", ch + 1);
    std::fprintf(f, "\n");
}

size_t frame_samples(const Frame &frame)
{
    for (const auto &codes : frame.codes)
        if (!codes.empty())
            return codes.size();
    return 0;
}

// Row i is at time (index_offset + i - trigger_index) / rate.
void write_rows(std::FILE *f, const Setup &setup, const Frame &frame, long trigger_index, double rate,
                long index_offset)
{
    const Settings &s = setup.s;
    size_t count = frame_samples(frame);
    for (size_t i = 0; i < count; i++) {
        std::fprintf(f, "%.9g", (static_cast<long>(i) + index_offset - trigger_index) / rate);
        for (int ch = 0; ch < CHANNELS; ch++)
            if ((s.mask >> ch) & 1)
                std::fprintf(f, ",%.6g",
                             code_to_volts(frame.codes[ch][i], s.level[ch], s.vdiv[ch], setup.probe[ch]));
        std::fprintf(f, "\n");
    }
}

void refuse_existing(const std::filesystem::path &path)
{
    if (std::filesystem::exists(path))
        throw std::invalid_argument("refusing to overwrite " + path.string());
}

std::FILE *create(const std::filesystem::path &path)
{
    refuse_existing(path);
    std::FILE *f = std::fopen(path.c_str(), "w");
    if (!f)
        throw std::runtime_error("cannot write " + path.string());
    return f;
}

Device open_device()
{
    Device device(std::make_unique<LibusbTransport>(HANTEK_6254BD.usb_vendor, HANTEK_6254BD.usb_product));
    device.open();
    return device;
}

int cmd_info()
{
    Device device = open_device();
    const DeviceInfo &info = device.info();
    std::printf("FPGA version: 0x%04x\n", info.fpga_version);
    std::printf("PCB version:  %s\n", info.pcb_version.c_str());
    std::printf("Serial:       %s\n", info.serial.c_str());
    std::printf("Driver date:  %s\n", info.driver_date.c_str());
    std::printf("Offsets:      %s\n", device.offsets_calibrated() ? "calibrated (EEPROM)" : "uncalibrated");
    return 0;
}

int cmd_capture(const Args &a)
{
    Setup setup = channel_settings(a);
    Settings &s = setup.s;
    std::string timebase = a.get("timebase", "1ms");
    int tb = name_index(TIMEBASE_NAMES, timebase);
    if (tb < 0 || tb >= FIRST_ROLL_TIMEBASE)
        throw std::invalid_argument("--timebase: 2ns .. 200ms");
    s.timebase = static_cast<uint8_t>(tb);
    std::string sweep = a.get("sweep", "auto");
    if (sweep != "auto" && sweep != "normal" && sweep != "single")
        throw std::invalid_argument("--sweep: auto, normal or single");
    s.auto_sweep = sweep == "auto";
    int source = std::stoi(a.get("trigger-source", "1"));
    if (source < 1 || source > CHANNELS)
        throw std::invalid_argument("--trigger-source: 1 .. 4");
    s.trigger_source = static_cast<uint8_t>(source - 1);
    std::string slope = a.get("slope", "rising");
    if (slope != "rising" && slope != "falling")
        throw std::invalid_argument("--slope: rising or falling");
    s.slope = slope == "falling";
    int position = std::stoi(a.get("position", "50"));
    if (position < 0 || position > 100)
        throw std::invalid_argument("--position: 0 .. 100");
    s.trigger_position = static_cast<uint8_t>(position);
    s.depth = static_cast<uint32_t>(std::stoul(a.get("depth", std::to_string(DEFAULT_DEPTH))));
    s.peak_detect = a.peak_detect;
    s.bandwidth_limit = per_channel(a.get("bandwidth-limit", "off"), "bandwidth-limit", [](const std::string &v) {
        if (v != "on" && v != "off")
            throw std::invalid_argument("--bandwidth-limit: on or off");
        return v == "on";
    });
    double rate = std::stod(a.get("sample-rate", "0"));
    if (rate < 0 || rate > SAMPLE_CLOCK)
        throw std::invalid_argument("--sample-rate must be above 0 and at most 125e6");
    s.divider = rate > 0 ? divider_for_rate(rate) : 0;
    setup.trigger_volts = std::stod(a.get("trigger-level", "0"));
    s.trigger_level = trigger_code(s, setup.probe, setup.trigger_volts);
    check_depth(s);

    int count = sweep == "single" ? 1 : std::stoi(a.get("count", "1"));
    auto timeout = seconds_option(a, "timeout", "10");
    std::filesystem::path base = a.require("output");
    std::vector<std::filesystem::path> paths;
    for (int i = 0; i < count; i++) {
        if (count == 1) {
            paths.push_back(base);
        } else {
            char suffix[16];
            std::snprintf(suffix, sizeof(suffix), "_%04d", i);
            paths.push_back(base.parent_path() / (base.stem().string() + suffix + base.extension().string()));
        }
        refuse_existing(paths.back());
    }

    Device device = open_device();
    device.configure(s);
    std::this_thread::sleep_for(FRONTEND_SETTLE);
    long trigger_index = static_cast<long>(s.depth) * s.trigger_position / 100;
    for (const auto &path : paths) {
        device.rearm(s); // also: the device holds a finished capture until started again
        unsigned int status = wait_ready(device, timeout);
        Frame frame = device.read_frame(s, status);

        char trigger[256];
        std::snprintf(trigger, sizeof(trigger),
                      "trigger: CH%d %s at %g V (code %u), position %u%% (t=0 at sample %ld)", source,
                      slope.c_str(), setup.trigger_volts, s.trigger_level, s.trigger_position, trigger_index);
        std::string sweep_line = "sweep: " + sweep + ", triggered: " + (frame.triggered ? "yes" : "NO")
                                 + ", peak detect: "
                                 + (s.peak_detect ? "on, samples alternate maximum and minimum" : "off");
        std::string tb_text = s.divider ? "set by --sample-rate (divider " + std::to_string(s.divider) + ")"
                                        : timebase + "/div";
        std::FILE *f = create(path);
        write_header(f, "capture", device, setup, frame.sample_rate, tb_text, {sweep_line, trigger});
        write_columns(f, s.mask);
        write_rows(f, setup, frame, trigger_index, frame.sample_rate, 0);
        std::fclose(f);
        std::printf("%s: %u samples at %g Sa/s, triggered: %s\n", path.c_str(), s.depth, frame.sample_rate,
                    frame.triggered ? "yes" : "no");
    }
    return 0;
}

int cmd_roll(const Args &a)
{
    Setup setup = channel_settings(a);
    Settings &s = setup.s;
    std::string timebase = a.get("timebase", "500ms");
    int tb = name_index(TIMEBASE_NAMES, timebase);
    if (tb < FIRST_ROLL_TIMEBASE)
        throw std::invalid_argument("--timebase: 500ms .. 1000s");
    s.timebase = static_cast<uint8_t>(tb);
    s.auto_sweep = true;
    s.trigger_position = 50;
    s.depth = DEFAULT_DEPTH;
    s.roll = true;
    s.trigger_level = trigger_code(s, setup.probe, 0.0);
    double duration = std::stod(a.require("duration"));
    std::filesystem::path path = a.require("output");
    refuse_existing(path);

    Device device = open_device();
    device.configure(s);
    double rate = capture_rate(s);
    std::FILE *f = create(path);
    write_header(f, "roll recording", device, setup, rate, timebase + "/div", {});
    write_columns(f, s.mask);
    RollState state;
    long written = 0;
    auto deadline = Clock::now() + std::chrono::duration<double>(duration);
    while (Clock::now() < deadline) {
        Frame block = device.roll_read(s, state);
        long count = static_cast<long>(frame_samples(block));
        if (count) {
            write_rows(f, setup, block, 0, rate, written);
            written += count;
            std::fflush(f);
        }
        std::this_thread::sleep_for(ROLL_POLL);
    }
    std::fclose(f);
    std::printf("%s: %ld samples at %g Sa/s\n", path.c_str(), written, rate);
    return 0;
}

std::vector<uint8_t> read_binary(const std::filesystem::path &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw std::invalid_argument("cannot read " + path.string());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write_new_binary(const std::filesystem::path &path, const std::vector<uint8_t> &data)
{
    refuse_existing(path);
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
    out.close();
    if (!out)
        throw std::runtime_error("cannot write " + path.string());
}

int cmd_calibrate(const Args &a)
{
    std::vector<int> channels;
    for (const auto &c : split(a.get("channels", "1,2,3,4"))) {
        int n = std::stoi(c);
        if (n < 1 || n > CHANNELS)
            throw std::invalid_argument("--channels: " + c);
        channels.push_back(n - 1);
    }
    std::filesystem::path output = a.require("output");
    refuse_existing(output);
    auto timeout = seconds_option(a, "timeout", "5");

    Device device = open_device();
    OffsetTable base = a.options.count("base") ? calibration::decode_image(read_binary(a.get("base", "")))
                                               : device.stored_offsets();
    std::atomic<bool> cancel{false};
    auto results = calibration::run(
        device, channels,
        [&](const calibration::Progress &p) {
            int i = calibration::table_index(p.point.channel, p.point.vdiv, p.point.timebase);
            int old0 = base[i] - calibration::STORE_BIAS, old255 = base[i + 1] - calibration::STORE_BIAS;
            std::printf("[%2d/%d] CH%d %5s/div %5s/div: code 0 -> %5d (was %5d, %+d), code 255 -> %5d (was %5d, %+d)\n",
                        p.done, p.total, p.point.channel + 1, std::string(VDIV_NAMES[p.point.vdiv]).c_str(),
                        std::string(TIMEBASE_NAMES[p.point.timebase]).c_str(), p.result.code0, old0,
                        p.result.code0 - old0, p.result.code255, old255, p.result.code255 - old255);
            std::fflush(stdout);
        },
        cancel, timeout);
    write_new_binary(output, calibration::encode_image(calibration::store(base, results)));
    std::printf("%s: offset table with %zu new values; the EEPROM is unchanged\n", output.c_str(),
                results.size() * 2);
    return 0;
}

int cmd_backup_calibration(const Args &a)
{
    std::filesystem::path output = a.require("output");
    refuse_existing(output);
    Device device = open_device();
    write_new_binary(output, device.read_offset_image());
    std::printf("%s: offset table image saved\n", output.c_str());
    return 0;
}

int cmd_write_calibration(const Args &a)
{
    std::filesystem::path image_path = a.require("image");
    std::filesystem::path backup = a.get("backup", image_path.string() + ".before-write.bin");
    auto image = read_binary(image_path);
    Device device = open_device();
    auto current = device.read_offset_image();
    int differ = 0;
    for (size_t i = 0; i + 1 < current.size() && i + 1 < image.size(); i += 2)
        differ += current[i] != image[i] || current[i + 1] != image[i + 1];
    std::printf("device vs image: %d of %zu values differ\n", differ, current.size() / 2);
    if (differ == 0 && image.size() == current.size()) {
        std::printf("nothing to do\n");
        return 0;
    }
    device.write_offset_image(image, backup);
    std::printf("previous table saved to %s; written and verified\n", backup.c_str());
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    try {
        if (argc == 2 && std::string(argv[1]) == "--version") {
            std::printf("h6xx4-cli %s\n", OH6XX4_VERSION);
            return 0;
        }
        Args a = parse_args(argc, argv);
        if (a.command == "info")
            return cmd_info();
        if (a.command == "capture")
            return cmd_capture(a);
        if (a.command == "roll")
            return cmd_roll(a);
        if (a.command == "calibrate")
            return cmd_calibrate(a);
        if (a.command == "backup-calibration")
            return cmd_backup_calibration(a);
        if (a.command == "write-calibration")
            return cmd_write_calibration(a);
        throw std::invalid_argument("unknown command " + a.command);
    } catch (const std::invalid_argument &e) {
        std::fprintf(stderr, "h6xx4-cli: %s\n\n%s", e.what(), USAGE);
        return 2;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "h6xx4-cli: %s\n", e.what());
        return 1;
    }
}
