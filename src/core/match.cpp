// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "match.h"

#include <algorithm>

namespace properprobe {

std::vector<BsdlMatch> matchBsdl(Chain &chain, const std::vector<BsdlList> &files)
{
    std::vector<BsdlMatch> out(files.size());
    // All instruction lengths must be known before anything can be measured.
    for (size_t i = 0; i < files.size(); ++i) {
        const BsdlList &l = files[i];
        if (l.empty())
            continue;
        const bool agree = std::all_of(l.begin(), l.end(), [&](const auto &b) {
            return b->irLength == l[0]->irLength && b->sampleOpcode() == l[0]->sampleOpcode();
        });
        if (!agree) {
            out[i].status = MatchStatus::Conflict;
            continue;
        }
        out[i].index = 0;
        chain.assign(i, l[0]);
    }
    for (size_t i = 0; i < files.size(); ++i) {
        const BsdlList &l = files[i];
        BsdlMatch &m = out[i];
        if (m.index < 0)
            continue;
        std::vector<int> left;
        try {
            int longest = 0;
            for (const auto &b : l)
                longest = std::max(longest, b->boundaryLength);
            const auto length = chain.measureBoundary(i, longest);
            m.measured = true;
            for (size_t k = 0; k < l.size(); ++k)
                if (length == l[k]->boundaryLength)
                    left.push_back(int(k));
        } catch (const ChainError &) { // cannot be measured, keep all of them
            for (size_t k = 0; k < l.size(); ++k)
                left.push_back(int(k));
        }
        m.index = left.empty() ? -1 : left[0];
        m.status = left.empty() ? MatchStatus::Wrong : left.size() == 1 ? MatchStatus::Unique : MatchStatus::Several;
    }
    for (size_t i = 0; i < files.size(); ++i)
        if (!files[i].empty())
            chain.assign(i, out[i].index < 0 ? nullptr : files[i][size_t(out[i].index)]);
    return out;
}

const char *manufacturer(uint32_t idcode)
{
    switch ((idcode >> 1) & 0x7ff) { // JEDEC JEP106
    case 0x017: return "Texas Instruments";
    case 0x020: return "STMicroelectronics";
    case 0x021: return "Lattice";
    case 0x049: return "Xilinx / AMD";
    case 0x06e: return "Altera / Intel";
    case 0x23b: return "ARM";
    }
    return "";
}

} // namespace properprobe
