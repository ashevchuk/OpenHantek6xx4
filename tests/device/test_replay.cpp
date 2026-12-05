// SPDX-License-Identifier: GPL-3.0-or-later
//
// Replays the recorded vendor SDK traffic (tests/data/replay.tar.xz, written
// by tests/tools/gen_replay.py) against Device: every transfer must match the
// recording in order and content, nothing may be left unsent, and the codes
// read must equal the SDK's.

#include <h6xx4/device.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace h6xx4;

namespace {

struct ReplayMismatch : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Record {
    std::string op; // co, ci, bo, bi
    unsigned int request = 0, value = 0;
    size_t length = 0;
    std::vector<uint8_t> data;
};

std::vector<uint8_t> from_hex(const std::string &s)
{
    std::vector<uint8_t> out;
    for (size_t i = 0; i + 1 < s.size(); i += 2)
        out.push_back(static_cast<uint8_t>(std::stoi(s.substr(i, 2), nullptr, 16)));
    return out;
}

std::string to_hex(const std::vector<uint8_t> &d)
{
    std::string out;
    char b[3];
    for (uint8_t x : d) {
        std::snprintf(b, sizeof(b), "%02x", x);
        out += b;
    }
    return out;
}

class ReplayTransport : public Transport {
public:
    explicit ReplayTransport(std::vector<Record> records) : records_(std::move(records)) {}

    bool finished() const { return position_ == records_.size(); }
    size_t position() const { return position_; }

    void control_out(uint8_t request, uint16_t value, const std::vector<uint8_t> &data) override
    {
        const Record &r = next("co");
        expect(r.request == request && r.value == value && r.data == data,
               "control out " + std::to_string(request) + " " + to_hex(data) + ", recorded "
                   + std::to_string(r.request) + " " + to_hex(r.data));
    }

    std::vector<uint8_t> control_in(uint8_t request, uint16_t value, uint16_t length) override
    {
        const Record &r = next("ci");
        expect(r.request == request && r.value == value && r.length == length,
               "control in " + std::to_string(request) + "/" + std::to_string(length) + ", recorded "
                   + std::to_string(r.request) + "/" + std::to_string(r.length));
        return r.data;
    }

    void bulk_out(const std::vector<uint8_t> &data) override
    {
        const Record &r = next("bo");
        expect(r.data == data, "bulk out " + to_hex(data) + ", recorded " + to_hex(r.data));
    }

    // The SDK reads in 512-byte packets; one read here takes as many
    // consecutive recorded packets as the length covers.
    std::vector<uint8_t> bulk_in(size_t length) override
    {
        std::vector<uint8_t> out;
        do {
            const Record &r = next("bi");
            out.insert(out.end(), r.data.begin(), r.data.end());
        } while (out.size() < length && position_ < records_.size() && records_[position_].op == "bi");
        if (out.size() > length)
            out.resize(length);
        return out;
    }

private:
    const Record &next(const std::string &op)
    {
        if (position_ >= records_.size())
            throw ReplayMismatch("transfer #" + std::to_string(position_) + " (" + op
                                 + ") beyond the recorded traffic");
        const Record &r = records_[position_];
        if (r.op != op)
            throw ReplayMismatch("transfer #" + std::to_string(position_) + ": recorded " + r.op + ", got " + op);
        position_++;
        return r;
    }

    void expect(bool ok, const std::string &what) const
    {
        if (!ok)
            throw ReplayMismatch("transfer #" + std::to_string(position_ - 1) + ": " + what);
    }

    std::vector<Record> records_;
    size_t position_ = 0;
};

struct RollRead {
    std::vector<Record> traffic;
    uint32_t last = 0;
    uint64_t count = 0;
};

struct Vector {
    std::string name;
    Settings settings;
    std::array<uint16_t, CAL_GAIN_LEN> sdk_gains{};
    std::vector<Record> open, configure, capture;
    std::vector<RollRead> roll_reads;
    bool has_result = false;
    unsigned int status = 0;
    long received = 0;
    std::array<std::string, CHANNELS> samples;
};

std::vector<Vector> load(const char *path)
{
    std::ifstream file(path);
    if (!file)
        throw std::runtime_error(std::string("cannot open ") + path);
    std::vector<Vector> vectors;
    std::vector<Record> *phase = nullptr;
    std::string line;
    while (std::getline(file, line)) {
        std::istringstream in(line);
        std::string tag;
        in >> tag;
        if (tag == "V") {
            Vector v;
            unsigned int x[20], roll;
            in >> v.name;
            for (auto &n : x)
                in >> n;
            in >> roll;
            if (!in)
                throw std::runtime_error("malformed vector line: " + line);
            Settings &s = v.settings;
            s.mask = static_cast<uint8_t>(x[0]);
            for (int i = 0; i < CHANNELS; i++) {
                s.vdiv[i] = static_cast<uint8_t>(x[1 + i]);
                s.coupling[i] = static_cast<uint8_t>(x[5 + i]);
                s.level[i] = static_cast<uint8_t>(x[9 + i]);
            }
            s.timebase = static_cast<uint8_t>(x[13]);
            s.auto_sweep = x[14];
            s.slope = static_cast<uint8_t>(x[15]);
            s.trigger_source = static_cast<uint8_t>(x[16]);
            s.trigger_level = static_cast<uint8_t>(x[17]);
            s.trigger_position = static_cast<uint8_t>(x[18]);
            s.depth = x[19];
            s.roll = roll;
            vectors.push_back(v);
            phase = nullptr;
        } else if (tag == "G") {
            for (auto &g : vectors.back().sdk_gains)
                in >> g;
        } else if (tag == "M") {
            std::string name;
            in >> name;
            Vector &v = vectors.back();
            if (name == "open")
                phase = &v.open;
            else if (name == "configure")
                phase = &v.configure;
            else if (name == "capture")
                phase = &v.capture;
            else if (name == "roll_read")
                phase = &v.roll_reads.emplace_back().traffic;
            else
                phase = nullptr;
        } else if (tag == "T") {
            Record r;
            std::string hex;
            in >> r.op;
            if (r.op == "co")
                in >> r.request >> r.value >> hex;
            else if (r.op == "ci")
                in >> r.request >> r.value >> r.length >> hex;
            else if (r.op == "bo")
                in >> hex;
            else
                in >> r.length >> hex;
            r.data = from_hex(hex);
            if (phase)
                phase->push_back(r);
        } else if (tag == "K") {
            RollRead &rr = vectors.back().roll_reads.back();
            in >> rr.last >> rr.count;
            phase = nullptr;
        } else if (tag == "E") {
            Vector &v = vectors.back();
            v.has_result = true;
            in >> v.status >> v.received;
        } else if (tag == "X") {
            int ch;
            in >> ch;
            in >> vectors.back().samples[ch];
        }
    }
    return vectors;
}

// Opens and configures as the SDK did, with the rest of the traffic queued
// behind. The configure traffic was produced with the SDK's decode of the
// gain table, so that table replaces the one read from the EEPROM.
Device open_and_configure(const Vector &v, const std::vector<Record> &rest, ReplayTransport *&transport)
{
    std::vector<Record> traffic = v.open;
    traffic.insert(traffic.end(), v.configure.begin(), v.configure.end());
    traffic.insert(traffic.end(), rest.begin(), rest.end());
    auto owned = std::make_unique<ReplayTransport>(traffic);
    transport = owned.get();
    Device device(std::move(owned), [](std::chrono::milliseconds) {});
    device.open();
    Calibration cal = device.calibration();
    cal.gains = v.sdk_gains;
    device.set_calibration(cal);
    device.configure(v.settings);
    if (transport->position() != v.open.size() + v.configure.size())
        throw ReplayMismatch("open and configure did not send the recorded transfers");
    return device;
}

void check_capture(const Vector &v)
{
    ReplayTransport *transport = nullptr;
    Device device = open_and_configure(v, v.capture, transport);

    unsigned int status = device.read_status();
    if (status != v.status)
        throw ReplayMismatch("status " + std::to_string(status) + ", SDK " + std::to_string(v.status));
    if (v.received < 0) {
        // The SDK drops this capture because of its signed pointer sum;
        // Device reads it, which goes past the recorded traffic.
        try {
            device.read_frame(v.settings, status);
        } catch (const ReplayMismatch &e) {
            if (std::string(e.what()).find("beyond the recorded traffic") != std::string::npos)
                return;
            throw;
        }
        throw ReplayMismatch("a capture the SDK dropped was read within its traffic");
    }
    Frame frame = device.read_frame(v.settings, status);
    if (!transport->finished())
        throw ReplayMismatch("unsent SDK transfers remain");
    for (int ch = 0; ch < CHANNELS; ch++) {
        if (!((v.settings.mask >> ch) & 1) || v.settings.coupling[ch] == GND)
            continue; // the SDK fills GND channels in its UI thread, not in the read
        if (to_hex(frame.codes[ch]) != v.samples[ch])
            throw ReplayMismatch("channel " + std::to_string(ch) + " samples differ from the SDK's");
    }
}

void check_roll(const Vector &v)
{
    std::vector<Record> reads;
    for (const auto &read : v.roll_reads)
        reads.insert(reads.end(), read.traffic.begin(), read.traffic.end());
    ReplayTransport *transport = nullptr;
    Device device = open_and_configure(v, reads, transport);

    RollState state;
    uint64_t total = 0;
    size_t end = transport->position();
    for (const auto &read : v.roll_reads) {
        end += read.traffic.size();
        Frame f = device.roll_read(v.settings, state);
        if (transport->position() != end)
            throw ReplayMismatch("a roll read did not send its recorded transfers");
        for (int ch = 0; ch < CHANNELS; ch++)
            if ((v.settings.mask >> ch) & 1) {
                total += f.codes[ch].size();
                break;
            }
        if (state.last != read.last || total != read.count)
            throw ReplayMismatch("roll state " + std::to_string(state.last) + "/" + std::to_string(total)
                                 + ", SDK " + std::to_string(read.last) + "/" + std::to_string(read.count));
    }
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s replay.txt\n", argv[0]);
        return 2;
    }
    std::vector<Vector> vectors;
    try {
        vectors = load(argv[1]);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 2;
    }

    int captures = 0, rolls = 0, failures = 0;
    for (const auto &v : vectors) {
        try {
            if (v.settings.roll) {
                check_roll(v);
                rolls++;
            } else if (v.has_result) {
                check_capture(v);
                captures++;
            } else {
                throw ReplayMismatch("vector without a capture result");
            }
        } catch (const std::exception &e) {
            std::printf("%s: %s\n", v.name.c_str(), e.what());
            failures++;
        }
    }
    std::printf("%zu vectors: %d captures, %d roll recordings, %d failures\n", vectors.size(), captures, rolls,
                failures);
    if (vectors.empty())
        return 1;
    return failures ? 1 : 0;
}
