// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "chain.h"
#include "line.h"

#include <chrono>
#include <map>

namespace properprobe {

// Finds out what the moving pins carry. Between the normal samples it watches
// one pin at a time in short bursts, until it knows the answer or gives up.
class Survey {
public:
    struct Pin {
        size_t device;
        int cell;
    };
    struct Finding {
        enum Kind { None, Fast, Clock, Uart, I2cClock, I2cData } kind = None;
        double frequency = 0; // Clock
        int baud = 0;         // Uart
        bool operator==(const Finding &) const = default;
    };
    // `hz` is the TCK for the normal samples.
    void setPins(std::vector<Pin> pins, double hz);
    void adapterChanged() { burstHz_ = 0; }
    // Tells the levels of a normal sample.
    void feed(const std::vector<Bits> &boundary);
    // Does at most one burst; true if a finding has changed.
    bool step(Chain &chain);
    const std::vector<Finding> &findings() const { return findings_; }

private:
    using Clock = std::chrono::steady_clock;
    struct State {
        LineAnalyzer line;
        std::optional<uint8_t> level;
        Clock::time_point moved;
        bool active = false, done = false;
        int tries = 0, windows = 0;
    };
    int choose() const;
    bool set(size_t pin, Finding f);

    std::vector<Pin> pins_;
    std::vector<State> states_;
    std::vector<Finding> findings_;
    std::map<std::pair<size_t, size_t>, I2cFinder> i2c_; // SCL, SDA
    double normalHz_ = 0, burstHz_ = 0; // 0: not known yet, < 0: not possible
    Clock::time_point next_;
};

} // namespace properprobe
