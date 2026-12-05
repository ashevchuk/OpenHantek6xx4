// SPDX-License-Identifier: GPL-3.0-or-later
//
// Protocol decoding with libsigrokdecode (the decoders of sigrok and
// PulseView). The protocols offered are UART, I2C, SPI, CAN and 1-Wire;
// their channels, options and annotation rows come from the decoders
// themselves. All calls may come from several threads; they are
// serialised, since the decoders run in one embedded Python interpreter.

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace decode {

struct Channel {
    std::string id;   // as the decoder names it, e.g. "rx", "scl"
    std::string name; // for the user, e.g. "RX"
    std::string description;
    bool optional;
};

struct Option {
    std::string id;
    std::string description;
    std::string defaultValue;
    std::vector<std::string> values; // the allowed values; empty: any of the default's type
};

struct Protocol {
    std::string id; // "uart", "i2c", "spi", "can", "onewire"
    std::string name;
    std::vector<Channel> channels;     // of the decoder at the bottom of the stack
    std::vector<Option> options;       // of the decoder at the bottom of the stack
    std::vector<std::string> rows;     // annotation rows of the whole stack, in order
};

// The protocols whose decoders loaded; empty when libsigrokdecode cannot
// start, with the reason in initError().
const std::vector<Protocol> &protocols();
std::string initError();
const Protocol *findProtocol(const std::string &id);

struct Annotation {
    uint64_t start; // first and last sample
    uint64_t end;
    int row; // index into Protocol::rows
    std::string text;
    std::string shortText; // the shortest of the decoder's texts
};

struct Result {
    std::vector<Annotation> annotations; // in the order the decoders produced them
    std::string error;                   // empty when decoding ran
};

// Decodes logic (one byte per sample, bit n = logic channel n) at
// sampleRate. channelBits maps decoder channel ids to bits; channels left
// out are not connected. options are by id, as text, converted to the
// type of the option's default value; options left out keep the default.
Result run(const std::string &protocol, const std::map<std::string, int> &channelBits,
           const std::map<std::string, std::string> &options, const std::vector<uint8_t> &logic, double sampleRate);

} // namespace decode
