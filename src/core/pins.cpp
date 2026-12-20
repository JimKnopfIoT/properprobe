// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pins.h"

namespace properprobe {

std::string choosePackage(const Bsdl &b, const std::string &wanted)
{
    for (const std::string &p : {wanted, b.defaultPackage})
        if (b.packages.count(p))
            return p;
    return b.packages.size() == 1 ? b.packages.begin()->first : std::string();
}

std::vector<PinMap> buildPinMap(const Bsdl &b, const std::string &package)
{
    const auto pkg = b.packages.find(choosePackage(b, package));

    std::vector<PinMap> out;
    std::map<std::string, size_t> index;
    for (const Port &p : b.ports) {
        PinMap m;
        m.port = p.name;
        m.mode = p.mode;
        if (pkg != b.packages.end())
            if (const auto it = pkg->second.find(p.name); it != pkg->second.end())
                m.pins = it->second;
        index[p.name] = out.size();
        out.push_back(std::move(m));
    }
    for (size_t i = 0; i < b.cells.size(); ++i) {
        const Cell &c = b.cells[i];
        const auto it = index.find(c.port);
        if (it == index.end())
            continue;
        PinMap &m = out[it->second];
        const int n = int(i);
        switch (c.function) {
        case CellFunction::Input:
        case CellFunction::Clock:
            m.inputCell = n;
            break;
        case CellFunction::ObserveOnly: // extra observer, a real input cell wins
            if (m.inputCell < 0)
                m.inputCell = n;
            break;
        case CellFunction::Output2:
        case CellFunction::Output3:
            m.outputCell = n;
            break;
        case CellFunction::Bidir: // one cell for both directions
            m.inputCell = m.outputCell = n;
            break;
        case CellFunction::Control:
        case CellFunction::ControlR:
        case CellFunction::Internal:
            break;
        }
    }
    return out;
}

PinState decodePin(const Bsdl &b, const PinMap &p, const Bits &bits)
{
    PinState s;
    if (p.inputCell >= 0)
        s.input = bits.at(size_t(p.inputCell)) != 0;
    if (p.outputCell < 0)
        return s;
    const Cell &c = b.cells.at(size_t(p.outputCell));
    if (c.controlCell && int(bits.at(size_t(*c.controlCell))) == c.disableValue) {
        switch (c.disableResult) {
        case DisableResult::Z: s.output = Drive::Z; break;
        case DisableResult::Weak0: s.output = Drive::Weak0; break;
        case DisableResult::Weak1: s.output = Drive::Weak1; break;
        case DisableResult::Pull0: s.output = Drive::Pull0; break;
        case DisableResult::Pull1: s.output = Drive::Pull1; break;
        case DisableResult::Keeper: s.output = Drive::Keeper; break;
        }
    } else {
        s.output = bits.at(size_t(p.outputCell)) ? Drive::High : Drive::Low;
    }
    return s;
}

const char *toString(Drive d)
{
    switch (d) {
    case Drive::None: return "-";
    case Drive::Low: return "0";
    case Drive::High: return "1";
    case Drive::Z: return "Z";
    case Drive::Weak0: return "WEAK0";
    case Drive::Weak1: return "WEAK1";
    case Drive::Pull0: return "PULL0";
    case Drive::Pull1: return "PULL1";
    case Drive::Keeper: return "KEEPER";
    }
    return "?";
}

} // namespace properprobe
