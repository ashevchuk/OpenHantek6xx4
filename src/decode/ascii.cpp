// SPDX-License-Identifier: GPL-3.0-or-later

#include "ascii.h"

#include <cctype>

namespace decode {

namespace {

constexpr int FIRST_PRINTABLE = 0x20;
constexpr int LAST_PRINTABLE = 0x7E;
constexpr size_t BYTE_DIGITS = 2;

} // namespace

std::string withAscii(const std::string &text)
{
    size_t start = text.find_last_of(" :");
    std::string word = text.substr(start == std::string::npos ? 0 : start + 1);
    if (word.size() > BYTE_DIGITS && word[0] == '0' && (word[1] == 'x' || word[1] == 'X'))
        word = word.substr(BYTE_DIGITS);
    if (word.size() != BYTE_DIGITS || !std::isxdigit(static_cast<unsigned char>(word[0]))
        || !std::isxdigit(static_cast<unsigned char>(word[1])))
        return text;
    int value = std::stoi(word, nullptr, 16);
    if (value < FIRST_PRINTABLE || value > LAST_PRINTABLE)
        return text;
    return text + " '" + static_cast<char>(value) + "'";
}

} // namespace decode
