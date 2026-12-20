// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "bits.h"

#include <stdexcept>

namespace properprobe {

struct TransportError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// What a JTAG adapter must do: clock TMS/TDI and, if tdo is set, sample TDO.
// tms and tdi have the same length. Throws TransportError if the adapter fails.
class Transport {
public:
    virtual ~Transport() = default;
    virtual void clock(const Bits &tms, const Bits &tdi, Bits *tdo) = 0;
    // Changes TCK and returns the new frequency in Hz, 0 if that is not possible.
    virtual double setSpeed(double /*hz*/) { return 0; }
    // Fastest TCK at which long calls of clock() run without pauses, 0 if unknown.
    virtual double burstSpeed() const { return 0; }
    // Time the adapter took for the last clock(), 0 if it adds nothing to the
    // pure clock cycles or does not know.
    virtual double transferTime() const { return 0; }
};

enum class TapState {
    Reset, Idle,
    SelectDr, CaptureDr, ShiftDr, Exit1Dr, PauseDr, Exit2Dr, UpdateDr,
    SelectIr, CaptureIr, ShiftIr, Exit1Ir, PauseIr, Exit2Ir, UpdateIr
};

TapState nextState(TapState s, bool tms);

// Every operation starts and ends in Run-Test/Idle.
class Tap {
public:
    explicit Tap(Transport &t) : t_(t) {}
    void reset();
    // Both return the bits that came out of TDO.
    Bits shiftIr(const Bits &tdi) { return shift(tdi, true); }
    Bits shiftDr(const Bits &tdi) { return shift(tdi, false); }
    // Reads the first `length` bits `count` times with even spacing.
    static constexpr int ExtraClocks = 5;
    std::vector<Bits> repeatDr(size_t length, size_t count);
    double setSpeed(double hz) { return t_.setSpeed(hz); }
    double burstSpeed() const { return t_.burstSpeed(); }
    double transferTime() const { return t_.transferTime(); }

private:
    Bits shift(const Bits &tdi, bool ir);
    Transport &t_;
};

} // namespace properprobe
