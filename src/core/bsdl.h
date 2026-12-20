// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace properprobe {

struct BsdlError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

enum class PortMode { In, Out, InOut, Buffer, Linkage };

enum class CellFunction { Input, Output2, Output3, Control, ControlR, Internal, Clock, Bidir, ObserveOnly };

// State of an output whose driver is switched off.
enum class DisableResult { Z, Weak0, Weak1, Pull0, Pull1, Keeper };

struct Port {
    std::string name; // "CLK", or "DATA(3)" for a vector element
    PortMode mode = PortMode::Linkage;
};

struct Cell {
    std::string type;  // "BC_1"
    std::string port;  // empty for '*'
    CellFunction function = CellFunction::Internal;
    char safe = 'X';
    std::optional<int> controlCell;
    int disableValue = 0;
    DisableResult disableResult = DisableResult::Z;
};

// Names are upper case: BSDL is case-insensitive.
struct Bsdl {
    std::string entity;
    std::string defaultPackage;
    std::vector<Port> ports;
    // package name -> port name -> package pins
    std::map<std::string, std::map<std::string, std::vector<std::string>>> packages;
    int irLength = 0;
    std::string irCapture;                                  // MSB first
    std::map<std::string, std::vector<std::string>> opcodes; // MSB first
    std::vector<std::string> idcodes;                        // MSB first, may contain X
    int boundaryLength = 0;
    std::vector<Cell> cells; // index = cell number; cell 0 is nearest TDO
    std::vector<std::string> warnings;

    // First opcode of the instruction, X replaced by 0; empty if undefined.
    std::string opcode(const std::string &instruction) const;
    // SAMPLE; some files only define the old name SAMPLE/PRELOAD.
    std::string sampleOpcode() const;
    bool matchesIdcode(uint32_t idcode) const;
    // Same, but any revision (upper four bits). True if the file has no IDCODE.
    bool isForChip(uint32_t idcode) const;
};

Bsdl parseBsdl(const std::string &text);
Bsdl loadBsdl(const std::string &path);

} // namespace properprobe
