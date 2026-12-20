// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace properprobe {

// One element per bit (0 or 1). Index 0 is the bit shifted first (LSB).
using Bits = std::vector<uint8_t>;

// BSDL writes patterns MSB first; the result is in shift order.
inline Bits bitsFromMsbString(const std::string &s)
{
    Bits b;
    b.reserve(s.size());
    for (auto it = s.rbegin(); it != s.rend(); ++it)
        b.push_back(*it == '1' ? 1 : 0);
    return b;
}

// Compares bits in shift order with an MSB-first pattern; X matches anything.
inline bool matchesPattern(const Bits &bits, const std::string &pattern)
{
    if (bits.size() != pattern.size())
        return false;
    for (size_t i = 0; i < bits.size(); ++i) {
        const char p = pattern[pattern.size() - 1 - i];
        if (p != 'X' && (p == '1') != (bits[i] != 0))
            return false;
    }
    return true;
}

inline Bits bitsFromU32(uint32_t v)
{
    Bits b(32);
    for (int i = 0; i < 32; ++i)
        b[i] = (v >> i) & 1u;
    return b;
}

} // namespace properprobe
