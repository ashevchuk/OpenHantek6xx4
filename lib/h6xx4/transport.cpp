// SPDX-License-Identifier: GPL-3.0-or-later

#include "transport.h"

#include <libusb.h>

namespace h6xx4 {

namespace {

constexpr unsigned int TIMEOUT_MS = 5000;
constexpr uint8_t VENDOR_OUT = LIBUSB_REQUEST_TYPE_VENDOR | LIBUSB_ENDPOINT_OUT;
constexpr uint8_t VENDOR_IN = LIBUSB_REQUEST_TYPE_VENDOR | LIBUSB_ENDPOINT_IN;
constexpr uint8_t EP_BULK_OUT = 0x02;
constexpr uint8_t EP_BULK_IN = 0x86;
constexpr int INTERFACE = 0;

void check(int ret, const std::string &what)
{
    if (ret < 0)
        throw UsbError(what + ": " + libusb_error_name(ret), ret);
}

} // namespace

UsbError::UsbError(const std::string &what, int code) : std::runtime_error(what), code_(code) {}

LibusbTransport::LibusbTransport(uint16_t vendor, uint16_t product)
{
    check(libusb_init(&context_), "libusb_init");
    handle_ = libusb_open_device_with_vid_pid(context_, vendor, product);
    if (!handle_) {
        libusb_exit(context_);
        throw UsbError("device not found or not accessible (check the udev rule)", LIBUSB_ERROR_NO_DEVICE);
    }
    int ret = libusb_claim_interface(handle_, INTERFACE);
    if (ret < 0) {
        libusb_close(handle_);
        libusb_exit(context_);
        check(ret, "claim interface");
    }
}

LibusbTransport::~LibusbTransport()
{
    libusb_release_interface(handle_, INTERFACE);
    libusb_close(handle_);
    libusb_exit(context_);
}

void LibusbTransport::control_out(uint8_t request, uint16_t value, const std::vector<uint8_t> &data)
{
    std::vector<uint8_t> buf(data);
    int ret = libusb_control_transfer(handle_, VENDOR_OUT, request, value, 0, buf.data(),
                                      static_cast<uint16_t>(buf.size()), TIMEOUT_MS);
    check(ret, "control out");
}

std::vector<uint8_t> LibusbTransport::control_in(uint8_t request, uint16_t value, uint16_t length)
{
    std::vector<uint8_t> buf(length);
    int ret = libusb_control_transfer(handle_, VENDOR_IN, request, value, 0, buf.data(), length, TIMEOUT_MS);
    check(ret, "control in");
    buf.resize(static_cast<size_t>(ret));
    return buf;
}

void LibusbTransport::bulk_out(const std::vector<uint8_t> &data)
{
    std::vector<uint8_t> buf(data);
    int transferred = 0;
    int ret = libusb_bulk_transfer(handle_, EP_BULK_OUT, buf.data(), static_cast<int>(buf.size()),
                                   &transferred, TIMEOUT_MS);
    check(ret, "bulk out");
    if (static_cast<size_t>(transferred) != buf.size())
        throw UsbError("bulk out: short transfer", LIBUSB_ERROR_IO);
}

std::vector<uint8_t> LibusbTransport::bulk_in(size_t length)
{
    std::vector<uint8_t> buf(length);
    int transferred = 0;
    int ret = libusb_bulk_transfer(handle_, EP_BULK_IN, buf.data(), static_cast<int>(length), &transferred,
                                   TIMEOUT_MS);
    check(ret, "bulk in");
    buf.resize(static_cast<size_t>(transferred));
    return buf;
}

} // namespace h6xx4
