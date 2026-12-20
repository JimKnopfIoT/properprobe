// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "bits.h"

#include <cstddef>
#include <string>
#include <vector>

namespace properprobe {

// What is known about a single line after watching it for a while.
struct LineReport {
    enum Kind {
        Unknown, // not enough seen, or no known pattern
        Quiet,   // no change at all
        TooFast, // most pulses are only one sample long, their true length is unknown
        Clock,   // regular pulses
        Uart
    } kind = Unknown;
    bool level = false;   // the latest one
    double seconds = 0;   // watched in total
    double step = 0;      // seconds between two samples
    long edges = 0;
    double shortest = 0, median = 0; // pulse lengths in seconds, 0: no complete pulse
    double frequency = 0; // Clock
    double duty = 0;      // Clock, 0..1
    int baud = 0;         // Uart, 8 data bits, no parity
    std::vector<uint8_t> bytes; // Uart, oldest first; empty if no start of a byte was certain
};

// Takes windows of evenly spaced samples. Between two windows time is missing.
class LineAnalyzer {
public:
    static constexpr size_t MaxWindows = 60;
    void add(Bits window, double step);
    void clear() { windows_.clear(); }
    LineReport report() const;
    const std::vector<Bits> &windows() const { return windows_; }

private:
    std::vector<Bits> windows_;
    double step_ = 0;
};

// Looks for I2C on two lines that were sampled together.
class I2cFinder {
public:
    struct Message {
        std::vector<uint8_t> bytes; // the first one is the address with the R/W bit
        std::vector<bool> acks;
        size_t start = 0;     // sample within its window
        bool restart = false; // follows the message before without a stop
    };
    void add(const Bits &scl, const Bits &sda);
    bool found() const { return good_ >= 3 && good_ >= 4 * bad_; }
    const std::vector<Message> &messages() const { return messages_; } // the first 1000

private:
    std::vector<Message> messages_;
    long good_ = 0, bad_ = 0;
};

// Bus functions of a pin, e.g. "USART1_TX"; empty if nothing is known.
std::string pinFunction(const std::string &entity, const std::string &port);

} // namespace properprobe
