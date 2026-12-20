// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "bsdl.h"
#include "tap.h"

#include <memory>

namespace properprobe {

struct ChainError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Device 0 is the one nearest to TDO.
struct Device {
    std::optional<uint32_t> idcode; // empty: the device only offers BYPASS
    int irLength = 0;               // 0: unknown
    std::shared_ptr<const Bsdl> bsdl;
};

enum class SampleStatus {
    Ok,      // bits are valid
    Rearmed, // a TAP lost its instruction; the frame was dropped, SAMPLE is loaded again
    Lost     // no usable chain (power off, cable, other devices)
};

struct Sample {
    SampleStatus status = SampleStatus::Lost;
    std::vector<Bits> boundary; // per device; empty for devices in BYPASS
    std::string message;        // set unless status is Ok
};

// Sent ahead of the preload data. It must come back right after the last
// register bit, which proves that the registers have the expected length.
constexpr uint32_t Sentinel = 0xA5C3961Eu;

// Levels of one cell, evenly spaced
struct Burst {
    Bits levels;
    int clocksPerSample = 0;
};

// Several cells sampled at the same time
struct Bursts {
    std::vector<Bits> levels;
    double step = 0; // seconds between two samples
};

// Only loads SAMPLE and BYPASS, so the board keeps running undisturbed.
class Chain {
public:
    explicit Chain(Transport &t) : tap_(t) {}

    // Resets the TAPs, reads the IDCODEs and measures the total IR length.
    // Throws ChainError with a readable reason.
    void detect();
    const std::vector<Device> &devices() const { return devices_; }
    // For other instructions than SAMPLE. disarm() makes the next sample load it again.
    Tap &tap() { return tap_; }
    void disarm() { armed_ = false; }
    int totalIrLength() const { return totalIr_; }

    void assign(size_t device, std::shared_ptr<const Bsdl> bsdl);
    void setIrLength(size_t device, int length);

    // Loads SAMPLE where a BSDL file is assigned and BYPASS elsewhere.
    void arm();
    // Length of the boundary register, empty if it is longer than `longest`.
    // Uses SAMPLE of the assigned BSDL file; the TAPs are reset afterwards.
    std::optional<int> measureBoundary(size_t device, int longest);
    // Takes one snapshot. Never throws ChainError; adapter failures still do.
    Sample sample();
    // Reads a single cell as fast as possible, for `clocks` TCK cycles. The
    // rest of the register is skipped, so cells near TDO are faster.
    Burst burst(size_t device, int cell, int clocks);
    // Seconds between two samples of such a burst at this TCK. Measured if the
    // adapter pauses between its commands.
    double burstStep(size_t device, int cell, int clocks, double hz);
    // For positions as returned by position(). Uses the TCK of the last setSpeed().
    Bursts bursts(const std::vector<size_t> &positions, int clocks);
    size_t position(size_t device, int cell) const; // in the scan of the whole chain
    // Sets the fastest TCK for bursts at which the chain still answers
    // correctly and returns it, 0 if the adapter cannot do that.
    double findBurstSpeed();
    double setSpeed(double hz) { return hz_ = tap_.setSpeed(hz); }
    double burstSpeed() const { return tap_.burstSpeed(); }

private:
    std::vector<std::optional<uint32_t>> readIds();
    int measureIr();
    void resolveIrLengths();
    // Loads SAMPLE into the chosen devices and BYPASS into the others.
    void loadSample(const std::vector<bool> &chosen);

    Tap tap_;
    std::vector<Device> devices_;
    int totalIr_ = 0;
    double hz_ = 0, startTime_ = -1; // of a burst, beyond its samples
    bool armed_ = false;
};

} // namespace properprobe
