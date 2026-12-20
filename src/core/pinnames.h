// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <string>
#include <vector>

namespace properprobe {

// Pin assignments from the constraint file of an FPGA or CPLD project.
enum class PinFileType {
    Qsf, // Altera / Intel Quartus
    Ucf, // Xilinx ISE
    Xdc, // Xilinx / AMD Vivado
};

struct PinName {
    std::string pin, signal;
};

// Lines that assign no pin are skipped.
std::vector<PinName> parsePinNames(const std::string &text, PinFileType type);

// Common form of PIN_12, P12 and 12. The balls of row P do not collide with
// it, because no package has both styles.
std::string normalPin(std::string pin);

} // namespace properprobe
