// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Hantek 6254BD over a Transport: start-up, configuration, frame
// capture, roll reads and the offset DAC. Transfer sequences follow the
// libsigrok driver and hantek6254-linux/hantek6254/device.py, which follow
// the vendor SDK. This object is the only user of its transport.

#pragma once

#include "dds.h"
#include "protocol.h"
#include "transport.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace h6xx4 {

constexpr unsigned int STATUS_TRIGGERED = 0x01;
constexpr unsigned int STATUS_READY = 0x02;
constexpr uint16_t CAL_OFFSET_VALID = 0xfbcf; // last value of a calibrated offset table
constexpr size_t OFFSET_IMAGE_LEN = 2 * CAL_OFFSET_LEN;

struct DeviceInfo {
    uint16_t fpga_version = 0;
    unsigned int pcb_number = 0;
    std::string pcb_version;
    std::string serial;
    std::string driver_date;
};

// Screen codes (0..255) per channel; empty for disabled channels. A GND
// coupled channel reads as its zero level, as in the vendor software.
struct Frame {
    Settings settings;
    bool triggered = false;
    double sample_rate = 0;
    std::array<std::vector<uint8_t>, CHANNELS> codes;
};

class Device {
public:
    using Pause = std::function<void(std::chrono::milliseconds)>;

    explicit Device(std::unique_ptr<Transport> transport, Pause pause = sleep);

    // Versions, ADC start-up and the calibration tables from the EEPROM.
    const DeviceInfo &open();
    const DeviceInfo &info() const { return info_; }
    // The tables configure() uses: sanitized, gains as stored (the full
    // table, as the vendor Windows software uses it).
    const Calibration &calibration() const { return cal_; }
    void set_calibration(const Calibration &cal) { cal_ = cal; }
    bool offsets_calibrated() const { return offsets_calibrated_; }
    // The offset table as read from the EEPROM at open(), before sanitizing.
    const std::array<uint16_t, CAL_OFFSET_LEN> &stored_offsets() const { return stored_offsets_; }

    // Reads the offset table image (EEPROM 0x1600, 1154 bytes) from the device.
    std::vector<uint8_t> read_offset_image();
    // Writes an offset table image to the EEPROM. The current image is saved
    // to backup first (an existing file is never overwritten), the write is
    // read back and compared, and the tables configure() uses are updated.
    // The image must end with the calibration marker 0xFBCF.
    void write_offset_image(const std::vector<uint8_t> &image, const std::filesystem::path &backup);

    // Applies the settings and arms a capture (roll mode streams instead).
    void configure(const Settings &s);
    void rearm(const Settings &s);
    unsigned int read_status();
    // Reads the frame after read_status() reported STATUS_READY.
    Frame read_frame(const Settings &s, unsigned int status);
    // Samples written since the previous roll read; count 0 when none.
    Frame roll_read(const Settings &s, RollState &state);
    void set_offset_dac(int ch, uint16_t dac);

    // Signal generator: amplitude calibration from the EEPROM, and commands from dds.h.
    float dds_calibration();
    void send(const dds::Packets &packets);

    static void sleep(std::chrono::milliseconds ms);

private:
    void command(const std::vector<uint8_t> &payload);
    std::vector<uint8_t> reply();
    std::vector<uint8_t> read_exact(uint8_t request, uint16_t address, uint16_t length);
    template <size_t N>
    void read_table(uint16_t address, std::array<uint16_t, N> &table);
    int64_t read_pointer();
    std::vector<uint8_t> read_block(uint32_t address, uint32_t length);
    Frame split(const Settings &s, const std::vector<uint8_t> &raw, uint32_t samples) const;

    std::unique_ptr<Transport> transport_;
    Pause pause_;
    DeviceInfo info_;
    Calibration cal_;
    bool offsets_calibrated_ = false;
    std::array<uint16_t, CAL_OFFSET_LEN> stored_offsets_{};
};

// Polls read_status() until STATUS_READY; throws std::runtime_error after
// timeout.
unsigned int wait_ready(Device &device, std::chrono::milliseconds timeout);

// Volts at the probe tip of one screen code.
float code_to_volts(uint8_t code, uint8_t level, unsigned int vdiv, float probe);

// Throws std::invalid_argument when the record length does not fit the
// enabled channels (whole 512-sample packets up to max_depth()).
void check_depth(const Settings &s);

} // namespace h6xx4
