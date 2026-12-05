// SPDX-License-Identifier: GPL-3.0-or-later
//
// Built instead of decoder.cpp without libsigrokdecode: no protocols.

#include "decoder.h"

namespace decode {

const std::vector<Protocol> &protocols()
{
    static const std::vector<Protocol> none;
    return none;
}

std::string initError()
{
    return "built without libsigrokdecode";
}

const Protocol *findProtocol(const std::string &)
{
    return nullptr;
}

Result run(const std::string &, const std::map<std::string, int> &, const std::map<std::string, std::string> &,
           const std::vector<uint8_t> &, double)
{
    return {{}, initError()};
}

} // namespace decode
