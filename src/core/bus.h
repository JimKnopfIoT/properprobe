// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "trigger.h"

#include <optional>

namespace properprobe {

constexpr size_t MaxBusWidth = 64;

// Several signals read as one number. Bit 0 is the last signal.
struct BusValue {
    uint64_t ones = 0, floating = 0, unknown = 0;
    int width = 0;
    bool operator==(const BusValue &) const = default;
    bool allFloating() const;
};

BusValue busValue(const std::vector<Level> &msbFirst);
BusValue busAt(const Capture &c, const std::vector<int> &tracks, double time);
// Time of the next change on any of the tracks, infinity if there is none.
double nextChange(const Capture &c, const std::vector<int> &tracks, double time);
// Hexadecimal. Z: digit or bus floats, X: digit floats in part, –: not known.
std::string toString(const BusValue &v);

// Hexadecimal pattern to trigger on, X matches any digit, 0x in front is
// allowed. Short patterns are filled with zeros.
struct BusPattern {
    std::string text;               // normalised
    std::vector<TriggerKind> kinds; // High, Low or None per signal
};
// Nothing if the pattern is invalid, does not fit or matches everything.
std::optional<BusPattern> parseBusPattern(std::string text, int width);

// Signals that differ only in one number, like D(0) to D(7) or AD3_N, are put
// in descending order; all others keep theirs. Returns indexes into names.
std::vector<int> busOrder(const std::vector<std::string> &names);
std::string busName(const std::vector<std::string> &names);

} // namespace properprobe
