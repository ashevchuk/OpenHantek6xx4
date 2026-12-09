// SPDX-License-Identifier: GPL-3.0-or-later
//
// Data bytes of the decoders, shown as hex, with their character beside them.

#pragma once

#include <string>

namespace decode {

// text with " 'c'" appended when its last word is one byte in hex ("55",
// "0x55") and that byte is a printable ASCII character; otherwise unchanged.
std::string withAscii(const std::string &text);

} // namespace decode
