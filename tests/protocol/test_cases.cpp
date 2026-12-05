// SPDX-License-Identifier: GPL-3.0-or-later
//
// Checks the command encoding against tests/data/cases.txt: recorded Android
// SDK traffic plus hardware-verified cases of the Python tool, in the format
// written by hantek6254-linux/driver-tests/gen_cases.py.

#include <h6xx4/description.h>
#include <h6xx4/protocol.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

using namespace h6xx4;

namespace {

std::string to_hex(const Command &c)
{
    std::string out;
    char byte[3];
    for (int i = 0; i < c.len; i++) {
        std::snprintf(byte, sizeof(byte), "%02x", c.data[i]);
        out += byte;
    }
    return out;
}

template <size_t N>
void read_table(std::istringstream &in, std::array<uint16_t, N> &table)
{
    for (auto &v : table)
        in >> v;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s cases.txt\n", argv[0]);
        return 2;
    }
    std::ifstream file(argv[1]);
    if (!file) {
        std::fprintf(stderr, "cannot open %s\n", argv[1]);
        return 2;
    }

    Calibration cal;
    Settings s;
    std::vector<Command> cmds;
    RollState roll_state;
    std::string name;
    unsigned int fpga = 0;
    size_t idx = 0;
    uint64_t roll_total = 0;
    int vectors = 0, failures = 0, raw_checks = 0, roll_checks = 0, address_checks = 0;
    bool failed_vector = false;

    auto check_count = [&]() {
        if (vectors && !failed_vector && idx != cmds.size()) {
            std::printf("%s: %zu commands built, %zu expected\n", name.c_str(), cmds.size(), idx);
            failures++;
        }
    };

    std::string line;
    while (std::getline(file, line)) {
        if (line.size() < 2)
            continue;
        std::istringstream in(line.substr(2));
        switch (line[0]) {
        case 'O':
            read_table(in, cal.offsets);
            break;
        case 'G':
            read_table(in, cal.gains);
            break;
        case 'R': {
            unsigned int raw, code;
            in >> raw >> code;
            raw_checks++;
            if (code_from_raw(static_cast<uint8_t>(raw)) != code) {
                std::printf("code_from_raw(%u) = %u, expected %u\n", raw,
                            code_from_raw(static_cast<uint8_t>(raw)), code);
                failures++;
            }
            break;
        }
        case 'V': {
            check_count();
            unsigned int v[20], pcb, roll, divider, bw;
            in >> name;
            for (auto &x : v)
                in >> x;
            in >> fpga >> pcb >> roll >> divider >> bw;
            if (!in) {
                std::printf("malformed vector line: %s\n", line.c_str());
                return 2;
            }
            s = Settings{};
            s.mask = static_cast<uint8_t>(v[0]);
            for (int i = 0; i < CHANNELS; i++) {
                s.vdiv[i] = static_cast<uint8_t>(v[1 + i]);
                s.coupling[i] = static_cast<uint8_t>(v[5 + i]);
                s.level[i] = static_cast<uint8_t>(v[9 + i]);
                s.bandwidth_limit[i] = (bw >> i) & 1;
            }
            s.timebase = static_cast<uint8_t>(v[13]);
            s.auto_sweep = v[14];
            s.slope = static_cast<uint8_t>(v[15]);
            s.trigger_source = static_cast<uint8_t>(v[16]);
            s.trigger_level = static_cast<uint8_t>(v[17]);
            s.trigger_position = static_cast<uint8_t>(v[18]);
            s.depth = v[19];
            s.roll = roll;
            s.divider = divider;
            roll_state = RollState{};
            roll_total = 0;
            cmds = build_configure(s, cal, static_cast<uint16_t>(fpga), pcb);
            idx = 0;
            failed_vector = false;
            vectors++;
            break;
        }
        case 'C': {
            if (failed_vector)
                break;
            std::string expected = line.substr(2);
            if (idx >= cmds.size()) {
                std::printf("%s: command %zu missing, expected %s\n", name.c_str(), idx, expected.c_str());
                failures++;
                failed_vector = true;
                break;
            }
            std::string got = to_hex(cmds[idx]);
            if (got != expected) {
                std::printf("%s: command %zu is %s, expected %s\n", name.c_str(), idx, got.c_str(),
                            expected.c_str());
                failures++;
                failed_vector = true;
            }
            idx++;
            break;
        }
        case 'S': {
            long long pointer, want_addr, want_last, want_total;
            in >> pointer >> want_addr >> want_last >> want_total;
            uint32_t address = 0, count = 0;
            bool planned = roll_step(roll_state, pointer, s.mask, address, count);
            if (planned)
                roll_total += count;
            roll_checks++;
            long long got_addr = planned ? static_cast<long long>(address) : -1;
            if (got_addr != want_addr || roll_state.last != want_last
                || static_cast<long long>(roll_total) != want_total) {
                std::printf("%s: roll read at pointer %lld gives address %lld, last %u, total %llu;"
                            " expected %lld, %lld, %lld\n",
                            name.c_str(), pointer, got_addr, roll_state.last,
                            static_cast<unsigned long long>(roll_total), want_addr, want_last, want_total);
                failures++;
            }
            break;
        }
        case 'P': {
            long long pointer;
            unsigned int expected;
            in >> pointer >> expected;
            address_checks++;
            uint32_t got = start_address(s, pointer, static_cast<uint16_t>(fpga));
            if (got != expected) {
                std::printf("%s: start address %u, expected %u\n", name.c_str(), got, expected);
                failures++;
            }
            break;
        }
        }
    }
    check_count();

    const auto &lengths = HANTEK_6254BD.record_lengths;
    if (lengths[4] != max_depth(0b0001) || lengths[3] != max_depth(0b0011) || lengths[2] != max_depth(0b1111)) {
        std::printf("record length limits disagree with max_depth()\n");
        failures++;
    }

    std::printf("%d vectors, %d raw codes, %d roll reads, %d start addresses, %d failures\n", vectors,
                raw_checks, roll_checks, address_checks, failures);
    if (vectors == 0 || raw_checks != 256) {
        std::printf("case file incomplete\n");
        return 1;
    }
    return failures ? 1 : 0;
}
