// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "chain.h"

namespace properprobe {

class DebugError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Reads memory through the ARM debug port of a Cortex-M chip while it runs.
// It never writes to memory and never halts the core; CoreControl does.
class ArmDebug {
public:
    ArmDebug(Chain &chain, size_t port);
    ~ArmDebug(); // switches the debug unit off again
    ArmDebug(const ArmDebug &) = delete;
    ArmDebug &operator=(const ArmDebug &) = delete;
    uint32_t read(uint32_t address); // a whole word
    std::vector<uint32_t> read(uint32_t address, size_t words);

protected:
    bool keepOn_ = false; // leaves the debug unit switched on at the end, as it does when it was on before
    uint32_t transfer(bool ap, bool read, int reg, uint32_t value);
    uint32_t get(bool ap, int reg);
    void put(bool ap, int reg, uint32_t value);
    void select(uint8_t instruction);
    void check();

private:
    Chain &chain_;
    size_t port_;
    int instruction_ = -1;
};

// What an STM32F1 tells about itself.
struct Stm32F1Info {
    uint32_t deviceId = 0;        // DBGMCU_IDCODE
    uint32_t options = 0;         // FLASH_OBR
    uint32_t writeProtection = 0; // FLASH_WRPR, 0 bits are protected
    int flashKb = 0, ramKb = 0;   // 0: unknown
    bool readProtected() const { return options & 2; }
    bool optionError() const { return options & 1; }
    bool hardwareWatchdog() const { return !(options & 4); } // runs from every reset on
};

// The number of the debug port if `device` is an STM32F1 right behind it, or -1.
int stm32F1DebugPort(const std::vector<Device> &devices, size_t device);
// Throws DebugError, TransportError.
Stm32F1Info readStm32F1(Chain &chain, size_t device);

} // namespace properprobe
