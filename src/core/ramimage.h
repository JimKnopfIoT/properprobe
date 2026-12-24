// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace properprobe {

struct ImageError : std::runtime_error {
    enum Kind {
        Damaged,  // not readable
        Flash,    // built to run from flash
        Elsewhere, // needs memory outside the RAM
        Vectors,  // does not begin with a usable vector table
        TooLarge
    };
    ImageError(Kind k, const std::string &text) : std::runtime_error(text), kind(k) {}
    Kind kind;
};

constexpr uint32_t RamStart = 0x20000000;

// A Cortex-M program that runs from RAM. Its vector table is at `base`.
struct RamImage {
    std::string format; // ELF, HEX or BIN
    uint32_t base = RamStart;
    std::vector<uint32_t> words;
    uint32_t stack() const { return words.at(0); }
    uint32_t entry() const { return words.at(1); }
    size_t size() const { return words.size() * 4; }
};

// Tells the format from the contents; a BIN file is meant for the start of the
// RAM. Throws ImageError.
RamImage parseRamImage(const std::vector<uint8_t> &file);
// Throws ImageError if the program does not fit into this much RAM.
void checkFits(const RamImage &image, size_t ramBytes);

} // namespace properprobe
