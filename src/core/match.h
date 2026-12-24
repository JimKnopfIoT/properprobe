// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "chain.h"

namespace properprobe {

using BsdlList = std::vector<std::shared_ptr<const Bsdl>>;

enum class MatchStatus {
    None,     // there were no files
    Unique,   // one file is left
    Several,  // several files fit equally well, usually other packages; the first is taken
    Wrong,    // the boundary register of the chip has another length than in all files
    Conflict  // the files disagree about SAMPLE, so nothing was loaded
};

struct BsdlMatch {
    MatchStatus status = MatchStatus::None;
    int index = -1;       // into the files of this device, -1: none
    bool measured = false; // the length was checked on the chip
};

// Chips of different families can share an IDCODE. Measures the boundary
// registers to find the right files and assigns them to the chain. `files`
// holds, for every device, the files whose IDCODE fits.
// The debug port in chips with an ARM core. It has no pins and needs no file.
inline bool isArmDebugPort(uint32_t idcode) { return (idcode & 0xfff) == 0x477; }

// The name behind the JEDEC number in an IDCODE, empty if it is not a common one.
const char *manufacturer(uint32_t idcode);

std::vector<BsdlMatch> matchBsdl(Chain &chain, const std::vector<BsdlList> &files);

} // namespace properprobe
