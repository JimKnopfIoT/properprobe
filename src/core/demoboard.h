// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "simchain.h"

namespace properprobe {

// Imaginary board for trying out the program: a sequencer CPLD that brings up
// the supplies, and a SoC that starts once its reset is released. The whole
// story repeats every Period seconds, including a supply with a late
// power-good signal and a short time without power.
class DemoBoard : public Transport {
public:
    static constexpr double Period = 14.0;

    DemoBoard();
    const std::vector<std::shared_ptr<const Bsdl>> &bsdl() const { return bsdl_; }
    // Moves the board to a time in seconds.
    void setTime(double t);
    void clock(const Bits &tms, const Bits &tdi, Bits *tdo) override { sim_.clock(tms, tdi, tdo); }

private:
    SimChain sim_;
    std::vector<std::shared_ptr<const Bsdl>> bsdl_;
    bool power_ = true;
};

} // namespace properprobe
