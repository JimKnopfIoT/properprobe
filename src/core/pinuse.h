// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "armdebug.h"

#include <map>
#include <string>

namespace properprobe {

// What the firmware of a chip has set a pin up for.
struct PinUse {
    enum Kind {
        NoClock,           // its port is switched off
        Reset,             // input without pull resistor, as after a reset
        PullUp, PullDown,  // input
        Output, OpenDrain, // set by the program itself
        Off,               // analog without a converter running: switched off
        Analog,
        Idle,              // handed over to a peripheral, but none of them is on
        Function           // used by a peripheral, see `function`
    } kind = NoClock;
    std::string function; // e.g. USART1_TX, several with " / "
    bool operator==(const PinUse &) const = default;
};
using PinUses = std::map<std::string, PinUse>; // by port name, e.g. PA9

// Reads it from the registers of a running STM32F1. Only registers whose
// reading has no effect are touched.
PinUses readPinUses(ArmDebug &debug);
// The port name behind the names of the JTAG pins, e.g. PA13 for JTMS.
std::string gpioName(const std::string &port);

} // namespace properprobe
