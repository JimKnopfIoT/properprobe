// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "armdebug.h"
#include "ramimage.h"

#include <functional>

namespace properprobe {

// Halts, restarts and changes a Cortex-M3. Everything here interferes with the
// running device. Nothing here writes to flash.
// The chip stays under control after the object is gone, until letGo().
class CoreControl : public ArmDebug {
public:
    CoreControl(Chain &chain, size_t port);

    struct Status {
        bool debug = false; // false: under control no longer, e.g. after a power cycle
        bool halted = false;
        bool lockup = false;   // crashed for good
        bool wasReset = false; // since the last call
    };
    Status status();
    void halt();
    void resume();
    // Stops at the very first instruction, all peripherals are in reset.
    void resetAndHalt();
    // The program in flash starts again, no longer under control.
    void restart();
    // Lets the processor run, no longer under control.
    void letGo();
    void write(uint32_t address, const std::vector<uint32_t> &words);
    // Both only while halted. 0-15: R0-R15, 16: xPSR
    uint32_t coreRegister(int number);
    void setCoreRegister(int number, uint32_t value);
    // Starts the program whose vector table is at `base`. Only while halted.
    void start(uint32_t base, uint32_t stack, uint32_t entry);

private:
    void store(uint32_t address, uint32_t value);
    void reset(bool halt);
};

// What the processor of an STM32F1 is doing, found out by reading only.
struct Running {
    bool fromRam = false; // the vector table in use belongs to a program in RAM
    bool halted = false;
    bool lockup = false;
};
Running whatRuns(Chain &chain, size_t device);

// Writes the program to RAM, compares it and starts it. If something goes
// wrong, the program in flash starts again. Refuses chips with read protection,
// as those need a power cycle to get back. Throws DebugError, ImageError,
// TransportError.
void runFromRam(Chain &chain, size_t device, const RamImage &image, const std::function<void(double)> &progress = {});

} // namespace properprobe
