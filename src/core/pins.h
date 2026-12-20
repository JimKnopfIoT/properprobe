// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "bits.h"
#include "bsdl.h"

namespace properprobe {

// What an output buffer does. None: the pin has no observable output.
enum class Drive { None, Low, High, Z, Weak0, Weak1, Pull0, Pull1, Keeper };

struct PinState {
    std::optional<bool> input; // level seen at the pin
    Drive output = Drive::None;
    bool operator==(const PinState &) const = default;
};

// One monitorable port and where to find it in the boundary register.
struct PinMap {
    std::string port;
    std::vector<std::string> pins; // empty if the package is unknown
    PortMode mode = PortMode::Linkage;
    int inputCell = -1;
    int outputCell = -1;

    bool observable() const { return inputCell >= 0 || outputCell >= 0; }
};

// The wanted package, else the file's default or its only one. Empty if that
// leaves more than one choice.
std::string choosePackage(const Bsdl &b, const std::string &wanted);
// All ports in file order, with the pins of choosePackage.
std::vector<PinMap> buildPinMap(const Bsdl &b, const std::string &package = {});
PinState decodePin(const Bsdl &b, const PinMap &p, const Bits &boundary);
const char *toString(Drive d);

} // namespace properprobe
