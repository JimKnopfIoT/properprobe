// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "bsdl.h"
#include "tap.h"

#include <memory>

namespace properprobe {

// A simulated device. Pins are set through `boundary`, the values that
// Capture-DR loads for SAMPLE.
struct SimDevice {
    std::shared_ptr<const Bsdl> bsdl;
    std::optional<uint32_t> idcode;
    Bits boundary;
    bool capturesInstruction = false; // like STM32F1: Capture-IR loads the last instruction

    std::string instruction; // active instruction, e.g. "SAMPLE"
    Bits preload;            // last boundary data taken over by Update-DR
    Bits ir, dr;             // shift registers
    Bits loadedIr;           // taken over by Update-IR, empty after a reset
};

// JTAG chain in software, clock by clock. Device 0 is nearest to TDO.
class SimChain : public Transport {
public:
    // The IDCODE comes from the BSDL file (X becomes 0).
    SimDevice &add(std::shared_ptr<const Bsdl> bsdl);
    SimDevice &device(size_t i) { return *devices_.at(i); }

    void clock(const Bits &tms, const Bits &tdi, Bits *tdo) override;
    // Power loss resets the TAPs; TDO then reads 0.
    void setPower(bool on);
    // Short brownout of one device: its TAP and instruction reset.
    void glitch(size_t i);
    bool extestSeen() const { return extest_; }
    // Levels that the pins take: in EXTEST from the preloaded data.
    Bits pins(size_t i) const { return devices_.at(i)->instruction == "EXTEST" ? driven(*devices_.at(i)) : devices_.at(i)->boundary; }
    long clocks() const { return clocks_; }

private:
    struct Node : SimDevice {
        TapState state = TapState::Reset;
    };
    static void resetNode(Node &n);
    static Bits driven(const Node &n);
    void leave(Node &n);

    std::vector<std::unique_ptr<Node>> devices_;
    bool power_ = true;
    bool extest_ = false;
    long clocks_ = 0;
};

} // namespace properprobe
