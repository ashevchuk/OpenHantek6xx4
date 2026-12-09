// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

struct libusb_context;
struct libusb_device_handle;

namespace h6xx4 {

class UsbError : public std::runtime_error {
public:
    UsbError(const std::string &what, int code);
    int code() const { return code_; }
    // The device is there but the user may not open it (no udev rule).
    bool accessDenied() const;

private:
    int code_;
};

// The four kinds of transfer the device protocol uses. Replaced by a
// recorded-traffic replay in the tests.
class Transport {
public:
    virtual ~Transport() = default;
    virtual void control_out(uint8_t request, uint16_t value, const std::vector<uint8_t> &data) = 0;
    virtual std::vector<uint8_t> control_in(uint8_t request, uint16_t value, uint16_t length) = 0;
    virtual void bulk_out(const std::vector<uint8_t> &data) = 0;
    // Reads up to length bytes; fewer when the device ends the transfer early.
    virtual std::vector<uint8_t> bulk_in(size_t length) = 0;
};

class LibusbTransport : public Transport {
public:
    // Opens the first device with this USB ID and claims interface 0.
    LibusbTransport(uint16_t vendor, uint16_t product);
    ~LibusbTransport() override;
    LibusbTransport(const LibusbTransport &) = delete;
    LibusbTransport &operator=(const LibusbTransport &) = delete;

    void control_out(uint8_t request, uint16_t value, const std::vector<uint8_t> &data) override;
    std::vector<uint8_t> control_in(uint8_t request, uint16_t value, uint16_t length) override;
    void bulk_out(const std::vector<uint8_t> &data) override;
    std::vector<uint8_t> bulk_in(size_t length) override;

private:
    libusb_context *context_ = nullptr;
    libusb_device_handle *handle_ = nullptr;
};

} // namespace h6xx4
