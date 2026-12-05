// SPDX-License-Identifier: GPL-3.0-or-later
//
// Buffer layout of Device::read_frame for every channel mask: n channels are
// interleaved sample by sample in channel order, and three enabled channels
// are read as four (slot = channel). The recorded vectors contain only mask
// 7 of the three-channel masks, where both rules give the same slots.

#include <h6xx4/device.h>

#include <cstdio>

using namespace h6xx4;

namespace {

constexpr uint32_t SAMPLES = 512;

// Answers status, pointer and read commands; the raw byte at interleave
// slot k is 40 + 40 * k, so each slot decodes to its own code.
class FakeTransport : public Transport {
public:
    void control_out(uint8_t, uint16_t, const std::vector<uint8_t> &) override {}
    std::vector<uint8_t> control_in(uint8_t, uint16_t, uint16_t length) override
    {
        std::vector<uint8_t> r(length, 0);
        r[0] = 1;
        return r;
    }
    void bulk_out(const std::vector<uint8_t> &data) override { last_command_ = data[0]; }
    std::vector<uint8_t> bulk_in(size_t length) override
    {
        if (last_command_ != 0x05)
            return std::vector<uint8_t>(length, 0);
        std::vector<uint8_t> out(length);
        for (size_t i = 0; i < length; i++)
            out[i] = static_cast<uint8_t>(40 + 40 * (i % slots));
        return out;
    }
    size_t slots = 1;

private:
    uint8_t last_command_ = 0;
};

} // namespace

int main()
{
    int failures = 0;
    for (uint8_t mask = 1; mask < 16; mask++) {
        auto owned = std::make_unique<FakeTransport>();
        FakeTransport *t = owned.get();
        t->slots = static_cast<size_t>(channels_read(mask));
        Device device(std::move(owned), [](std::chrono::milliseconds) {});

        Settings s;
        s.mask = mask;
        s.depth = SAMPLES;
        Frame f = device.read_frame(s, STATUS_READY);

        int slot = 0;
        for (int ch = 0; ch < CHANNELS; ch++) {
            if (!((mask >> ch) & 1)) {
                if (!f.codes[ch].empty()) {
                    std::printf("mask %u: disabled CH%d has samples\n", mask, ch + 1);
                    failures++;
                }
                continue;
            }
            int expected_slot = t->slots == CHANNELS ? ch : slot;
            slot++;
            uint8_t expected = code_from_raw(static_cast<uint8_t>(40 + 40 * expected_slot));
            if (f.codes[ch].size() != SAMPLES || f.codes[ch].front() != expected
                || f.codes[ch].back() != expected) {
                std::printf("mask %u: CH%d not read from slot %d\n", mask, ch + 1, expected_slot);
                failures++;
            }
        }
    }
    std::printf("15 masks, %d failures\n", failures);
    return failures ? 1 : 0;
}
