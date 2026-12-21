// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "simchain.h"

#include <algorithm>
#include <map>

namespace properprobe {

SimDevice &SimChain::add(std::shared_ptr<const Bsdl> bsdl)
{
    auto n = std::make_unique<Node>();
    if (!bsdl->idcodes.empty()) {
        uint32_t id = 0;
        for (char c : bsdl->idcodes.front())
            id = (id << 1) | (c == '1');
        n->idcode = id;
    }
    n->boundary.assign(size_t(bsdl->boundaryLength), 0);
    n->bsdl = std::move(bsdl);
    resetNode(*n);
    devices_.push_back(std::move(n));
    return *devices_.back();
}

void SimChain::resetNode(Node &n)
{
    n.state = TapState::Reset;
    n.instruction = n.idcode ? "IDCODE" : "BYPASS";
    n.ir.assign(size_t(n.bsdl->irLength), 0);
    n.loadedIr.clear();
    n.dr.assign(1, 0);
}

void SimChain::setPower(bool on)
{
    power_ = on;
    for (auto &n : devices_)
        resetNode(*n);
}

void SimChain::glitch(size_t i) { resetNode(*devices_.at(i)); }

// Inputs see what the enabled outputs of the boundary register drive.
Bits SimChain::driven(const Node &n)
{
    const Bsdl &b = *n.bsdl;
    Bits out = n.boundary;
    if (n.preload.size() != b.cells.size())
        return out;
    std::map<std::string, std::pair<int, int>> ports; // output cell, input cell
    for (size_t i = 0; i < b.cells.size(); ++i) {
        const Cell &c = b.cells[i];
        auto &[o, in] = ports.try_emplace(c.port, -1, -1).first->second;
        if (c.function == CellFunction::Output2 || c.function == CellFunction::Output3 || c.function == CellFunction::Bidir)
            o = int(i);
        if (c.function == CellFunction::Input || c.function == CellFunction::Bidir || c.function == CellFunction::Clock)
            in = int(i);
    }
    for (const auto &[port, cells] : ports) {
        const auto [o, in] = cells;
        if (port.empty() || o < 0 || in < 0)
            continue;
        const Cell &c = b.cells[size_t(o)];
        if (!c.controlCell || n.preload[size_t(*c.controlCell)] != c.disableValue)
            out[size_t(in)] = n.preload[size_t(o)];
    }
    return out;
}

// Capture and Update act on the clock that leaves the state.
void SimChain::leave(Node &n)
{
    const Bsdl &b = *n.bsdl;
    const bool boundary = n.instruction == "SAMPLE" || n.instruction == "EXTEST" || n.instruction == "PRELOAD";
    switch (n.state) {
    case TapState::CaptureIr: {
        std::string cap = b.irCapture;
        if (cap.empty())
            cap = std::string(size_t(b.irLength) - 2, '0') + "01";
        n.ir = n.capturesInstruction && !n.loadedIr.empty() ? n.loadedIr : bitsFromMsbString(cap);
        break;
    }
    case TapState::UpdateIr:
        n.loadedIr = n.ir;
        n.instruction = "BYPASS"; // also for unknown opcodes
        for (const auto &[name, codes] : b.opcodes)
            for (const auto &c : codes)
                if (matchesPattern(n.ir, c))
                    n.instruction = name == "SAMPLE/PRELOAD" ? "SAMPLE" : name;
        if (n.instruction == "EXTEST")
            extest_ = true;
        break;
    case TapState::CaptureDr:
        if (boundary)
            n.dr = n.instruction == "EXTEST" ? driven(n) : n.boundary;
        else if (n.instruction == "IDCODE" && n.idcode)
            n.dr = bitsFromU32(*n.idcode);
        else
            n.dr.assign(1, 0);
        break;
    case TapState::UpdateDr:
        if (boundary)
            n.preload = n.dr;
        break;
    default:
        break;
    }
}

void SimChain::clock(const Bits &tms, const Bits &tdi, Bits *tdo)
{
    if (tms.size() != tdi.size())
        throw TransportError("TMS and TDI differ in length");
    if (tdo)
        tdo->assign(tms.size(), 0);
    clocks_ += long(tms.size());
    if (!power_)
        return;
    for (size_t k = 0; k < tms.size(); ++k) {
        // From TDI towards TDO; `bit` is what the previous device puts out.
        uint8_t bit = tdi[k];
        for (auto it = devices_.rbegin(); it != devices_.rend(); ++it) {
            Node &n = **it;
            Bits *reg = n.state == TapState::ShiftIr ? &n.ir : n.state == TapState::ShiftDr ? &n.dr : nullptr;
            if (reg) {
                const uint8_t o = reg->front();
                std::rotate(reg->begin(), reg->begin() + 1, reg->end());
                reg->back() = bit;
                bit = o;
            } else {
                bit = 1; // TDO is high impedance, assume a pull-up
                leave(n);
            }
            n.state = nextState(n.state, tms[k]);
            if (n.state == TapState::Reset)
                resetNode(n);
        }
        if (tdo)
            (*tdo)[k] = bit;
    }
}

} // namespace properprobe
