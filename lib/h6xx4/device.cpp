// SPDX-License-Identifier: GPL-3.0-or-later

#include "device.h"

#include <libusb.h>

#include <fstream>
#include <stdexcept>
#include <thread>

namespace h6xx4 {

namespace {

constexpr uint8_t REQ_CHECK = 0xea;
constexpr uint8_t REQ_COMMAND_BEGIN = 0xb3;
constexpr uint8_t REQ_SPEED = 0xb2;
constexpr uint8_t REQ_EEPROM = 0xa2;
constexpr uint8_t REQ_ID = 0xe3;
constexpr uint16_t SPEED_REPLY_LEN = 10;
constexpr size_t REPLY_LEN = 512;

constexpr uint16_t INFO_ADDR = 0x1580;
constexpr uint16_t INFO_LEN = 71;
constexpr uint16_t ID_ADDR = 0x15f0;
constexpr uint16_t ID_LEN = 4;
constexpr uint16_t CAL_OFFSET_ADDR = 0x1600;
constexpr uint16_t CAL_GAIN_ADDR = 0x1b00;
constexpr size_t PCB_VERSION_OFFSET = 14;
constexpr size_t PCB_VERSION_LEN = 5;
constexpr size_t PCB_NUMBER_LEN = 6;
constexpr size_t SERIAL_OFFSET = 34;
constexpr size_t SERIAL_LEN = 8;
constexpr int FPGA_VERSION_REPEATS = 3; // the SDK sends the request three times before reading
constexpr size_t POINTER_LEN = 5;
constexpr auto STATUS_POLL = std::chrono::milliseconds(3); // the SDK polls every 3 ms

const std::vector<uint8_t> CHECK_PAYLOAD(10, 0);
const std::vector<uint8_t> COMMAND_BEGIN_PAYLOAD = {0x0f, 0x03, 0x03, 0x03, 0, 0, 0, 0, 0, 0};

struct InitRegister {
    int pause_ms;
    std::vector<uint8_t> data;
};

// ADC start-up register writes and the pause the vendor keeps before each.
const InitRegister INIT_REGISTERS[] = {
    {0, {0x08, 0, 0, 0x77, 0x47, 0x12, 0x04, 0}},
    {2, {0x08, 0, 0, 0x03, 0x00, 0x33, 0x04, 0}},
    {2, {0x08, 0, 0, 0x65, 0x00, 0x30, 0x02, 0}},
    {2, {0x08, 0, 0, 0x28, 0xf1, 0x0f, 0x02, 0}},
    {15, {0x08, 0, 0, 0x12, 0x38, 0x01, 0x02, 0}},
};

std::string ascii(const std::vector<uint8_t> &raw, size_t offset, size_t len)
{
    std::string out;
    for (size_t i = offset; i < offset + len; i++)
        if (raw[i] != 0xff)
            out += static_cast<char>(raw[i] < 0x80 ? raw[i] : '?');
    return out;
}

std::string hex(const std::vector<uint8_t> &raw)
{
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (uint8_t b : raw) {
        out += digits[b >> 4];
        out += digits[b & 15];
    }
    return out;
}

uint16_t le16(const uint8_t *p)
{
    return static_cast<uint16_t>(p[0] | p[1] << 8);
}

std::vector<uint8_t> start_command(bool auto_sweep, bool roll)
{
    return {0x03, 0, static_cast<uint8_t>((auto_sweep ? 1 : 0) | (roll ? 2 : 0)), 0};
}

} // namespace

Device::Device(std::unique_ptr<Transport> transport, Pause pause)
    : transport_(std::move(transport)), pause_(std::move(pause))
{
}

void Device::sleep(std::chrono::milliseconds ms)
{
    std::this_thread::sleep_for(ms);
}

void Device::command(const std::vector<uint8_t> &payload)
{
    transport_->control_out(REQ_COMMAND_BEGIN, 0, COMMAND_BEGIN_PAYLOAD);
    // The device answers 1 byte although the vendor software asks for 10.
    transport_->control_in(REQ_SPEED, 0, SPEED_REPLY_LEN);
    transport_->bulk_out(payload);
}

std::vector<uint8_t> Device::reply()
{
    transport_->control_in(REQ_SPEED, 0, SPEED_REPLY_LEN);
    return transport_->bulk_in(REPLY_LEN);
}

std::vector<uint8_t> Device::read_exact(uint8_t request, uint16_t address, uint16_t length)
{
    auto data = transport_->control_in(request, address, length);
    if (data.size() != length)
        throw UsbError("request 0x" + hex({request}) + ": " + std::to_string(data.size()) + " bytes, expected "
                           + std::to_string(length),
                       LIBUSB_ERROR_IO);
    return data;
}

template <size_t N>
void Device::read_table(uint16_t address, std::array<uint16_t, N> &table)
{
    transport_->control_out(REQ_COMMAND_BEGIN, 0, COMMAND_BEGIN_PAYLOAD);
    transport_->control_in(REQ_SPEED, 0, SPEED_REPLY_LEN);
    auto raw = read_exact(REQ_EEPROM, address, static_cast<uint16_t>(2 * N));
    for (size_t i = 0; i < N; i++)
        table[i] = le16(&raw[2 * i]);
}

const DeviceInfo &Device::open()
{
    // The vendor software sends this; the FX2 firmware stalls it.
    try {
        transport_->control_out(REQ_CHECK, 0, CHECK_PAYLOAD);
    } catch (const UsbError &e) {
        if (e.code() != LIBUSB_ERROR_PIPE)
            throw;
    }

    for (int i = 0; i < FPGA_VERSION_REPEATS; i++)
        command({0x0c, 0});
    auto version = reply();
    if (version.size() < 2)
        throw UsbError("FPGA version reply too short", LIBUSB_ERROR_IO);

    auto info = read_exact(REQ_EEPROM, INFO_ADDR, INFO_LEN);
    auto id = read_exact(REQ_ID, ID_ADDR, ID_LEN);
    for (const auto &reg : INIT_REGISTERS) {
        pause_(std::chrono::milliseconds(reg.pause_ms));
        command(reg.data);
    }

    read_table(CAL_OFFSET_ADDR, cal_.offsets);
    stored_offsets_ = cal_.offsets;
    offsets_calibrated_ = cal_.offsets.back() == CAL_OFFSET_VALID;
    sanitize_offsets(cal_.offsets.data());
    read_table(CAL_GAIN_ADDR, cal_.gains);
    sanitize_gains(cal_.gains.data());

    info_.fpga_version = le16(version.data());
    info_.pcb_number = pcb_number(&info[PCB_VERSION_OFFSET], PCB_NUMBER_LEN);
    info_.pcb_version = ascii(info, PCB_VERSION_OFFSET, PCB_VERSION_LEN);
    info_.serial = ascii(info, SERIAL_OFFSET, SERIAL_LEN);
    info_.driver_date = hex(id); // BCD, e.g. 20160531
    return info_;
}

void Device::configure(const Settings &s)
{
    if (!s.roll)
        check_depth(s);
    for (const auto &c : build_configure(s, cal_, info_.fpga_version, info_.pcb_number)) {
        pause_(std::chrono::milliseconds(c.pause_ms));
        command(std::vector<uint8_t>(c.data.begin(), c.data.begin() + c.len));
    }
}

void Device::rearm(const Settings &s)
{
    command(start_command(s.auto_sweep, false));
}

unsigned int Device::read_status()
{
    command({0x06, 0});
    auto r = reply();
    if (r.size() < 2)
        throw UsbError("status reply too short", LIBUSB_ERROR_IO);
    return le16(r.data());
}

int64_t Device::read_pointer()
{
    command({0x0d, 0});
    auto r = reply();
    if (r.size() < POINTER_LEN)
        throw UsbError("pointer reply too short", LIBUSB_ERROR_IO);
    return parse_pointer(r.data());
}

std::vector<uint8_t> Device::read_block(uint32_t address, uint32_t length)
{
    command({0x0e, 0, static_cast<uint8_t>(address & 0xff), static_cast<uint8_t>((address >> 8) & 0xff)});
    uint32_t half = length / 2;
    command({0x05, 0, static_cast<uint8_t>(half & 0xff), static_cast<uint8_t>((half >> 8) & 0xff)});
    transport_->control_in(REQ_SPEED, 0, SPEED_REPLY_LEN);
    auto data = transport_->bulk_in(length);
    if (data.size() != length)
        throw UsbError("read: " + std::to_string(data.size()) + " bytes, expected " + std::to_string(length),
                       LIBUSB_ERROR_IO);
    return data;
}

Frame Device::split(const Settings &s, const std::vector<uint8_t> &raw, uint32_t samples) const
{
    Frame f;
    f.settings = s;
    f.sample_rate = capture_rate(s);
    int n = channels_read(s.mask);
    int slot = 0;
    for (int ch = 0; ch < CHANNELS; ch++) {
        bool enabled = (s.mask >> ch) & 1;
        // Three enabled channels are read as four, in channel order.
        int this_slot = n == CHANNELS ? ch : slot;
        if (!enabled)
            continue;
        slot++;
        auto &codes = f.codes[ch];
        codes.resize(samples);
        for (uint32_t i = 0; i < samples; i++)
            codes[i] = s.coupling[ch] == GND ? s.level[ch] : code_from_raw(raw[i * n + this_slot]);
    }
    return f;
}

Frame Device::read_frame(const Settings &s, unsigned int status)
{
    int64_t pointer = read_pointer();
    int n = channels_read(s.mask);
    auto raw = read_block(start_address(s, pointer, info_.fpga_version), n * s.depth);
    Frame f = split(s, raw, s.depth);
    f.triggered = status & STATUS_TRIGGERED;
    return f;
}

Frame Device::roll_read(const Settings &s, RollState &state)
{
    uint32_t address = 0, count = 0;
    if (!roll_step(state, read_pointer(), s.mask, address, count)) {
        Frame empty;
        empty.settings = s;
        empty.sample_rate = capture_rate(s);
        return empty;
    }
    int n = channels_read(s.mask);
    return split(s, read_block(address, n * count), count);
}

std::vector<uint8_t> Device::read_offset_image()
{
    return read_exact(REQ_EEPROM, CAL_OFFSET_ADDR, static_cast<uint16_t>(OFFSET_IMAGE_LEN));
}

void Device::write_offset_image(const std::vector<uint8_t> &image, const std::filesystem::path &backup)
{
    if (image.size() != OFFSET_IMAGE_LEN)
        throw std::invalid_argument("offset table image: " + std::to_string(image.size()) + " bytes, expected "
                                    + std::to_string(OFFSET_IMAGE_LEN));
    if (le16(&image[OFFSET_IMAGE_LEN - 2]) != CAL_OFFSET_VALID)
        throw std::invalid_argument("offset table image does not end with the calibration marker");
    if (std::filesystem::exists(backup))
        throw std::invalid_argument("backup " + backup.string() + " already exists");

    auto current = read_offset_image();
    {
        std::ofstream out(backup, std::ios::binary);
        out.write(reinterpret_cast<const char *>(current.data()), static_cast<std::streamsize>(current.size()));
        out.close();
        if (!out)
            throw std::runtime_error("cannot write backup " + backup.string());
    }

    transport_->control_out(REQ_EEPROM, CAL_OFFSET_ADDR, image);
    auto readback = read_offset_image();
    if (readback != image)
        throw UsbError("EEPROM write verify failed; the previous table is in " + backup.string(), LIBUSB_ERROR_IO);

    for (size_t i = 0; i < CAL_OFFSET_LEN; i++)
        stored_offsets_[i] = le16(&image[2 * i]);
    cal_.offsets = stored_offsets_;
    offsets_calibrated_ = true;
    sanitize_offsets(cal_.offsets.data());
}

float Device::dds_calibration()
{
    std::array<uint16_t, dds::CAL_WORDS> words{};
    read_table(dds::CAL_ADDR, words);
    return dds::calibration({words.begin(), words.end()});
}

void Device::send(const dds::Packets &packets)
{
    for (const auto &p : packets)
        command(p);
}

void Device::set_offset_dac(int ch, uint16_t dac)
{
    command({static_cast<uint8_t>(ch == 0 ? 0 : 1 << (ch - 1)), 0, static_cast<uint8_t>(dac & 0xff),
             static_cast<uint8_t>(dac >> 8)});
}

unsigned int wait_ready(Device &device, std::chrono::milliseconds timeout)
{
    auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        unsigned int status = device.read_status();
        if (status & STATUS_READY)
            return status;
        if (std::chrono::steady_clock::now() > deadline)
            throw std::runtime_error("no capture within " + std::to_string(timeout.count()) + " ms");
        Device::sleep(STATUS_POLL);
    }
}

float code_to_volts(uint8_t code, uint8_t level, unsigned int vdiv, float probe)
{
    return (code - level) * volts_per_code(vdiv, probe);
}

void check_depth(const Settings &s)
{
    uint32_t limit = max_depth(s.mask);
    if (s.depth % DEPTH_STEP || s.depth < DEPTH_STEP || s.depth > limit)
        throw std::invalid_argument("record length must be a multiple of " + std::to_string(DEPTH_STEP)
                                    + " up to " + std::to_string(limit) + " for these channels");
}

} // namespace h6xx4
