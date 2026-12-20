// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "tap.h"

namespace properprobe {

TapState nextState(TapState s, bool tms)
{
    using S = TapState;
    switch (s) {
    case S::Reset: return tms ? S::Reset : S::Idle;
    case S::Idle: return tms ? S::SelectDr : S::Idle;
    case S::SelectDr: return tms ? S::SelectIr : S::CaptureDr;
    case S::CaptureDr: return tms ? S::Exit1Dr : S::ShiftDr;
    case S::ShiftDr: return tms ? S::Exit1Dr : S::ShiftDr;
    case S::Exit1Dr: return tms ? S::UpdateDr : S::PauseDr;
    case S::PauseDr: return tms ? S::Exit2Dr : S::PauseDr;
    case S::Exit2Dr: return tms ? S::UpdateDr : S::ShiftDr;
    case S::UpdateDr: return tms ? S::SelectDr : S::Idle;
    case S::SelectIr: return tms ? S::Reset : S::CaptureIr;
    case S::CaptureIr: return tms ? S::Exit1Ir : S::ShiftIr;
    case S::ShiftIr: return tms ? S::Exit1Ir : S::ShiftIr;
    case S::Exit1Ir: return tms ? S::UpdateIr : S::PauseIr;
    case S::PauseIr: return tms ? S::Exit2Ir : S::PauseIr;
    case S::Exit2Ir: return tms ? S::UpdateIr : S::ShiftIr;
    case S::UpdateIr: return tms ? S::SelectDr : S::Idle;
    }
    return S::Reset;
}

void Tap::reset()
{
    // Five clocks with TMS high reach Reset from any state.
    const Bits tms{1, 1, 1, 1, 1, 0};
    t_.clock(tms, Bits(tms.size(), 1), nullptr);
}

std::vector<Bits> Tap::repeatDr(size_t length, size_t count)
{
    Bits tms, tdo;
    for (size_t i = 0; i < count; ++i) {
        tms.insert(tms.end(), {1, 0, 0}); // Select, Capture, Shift
        tms.insert(tms.end(), length, 0);
        tms.back() = 1;
        tms.insert(tms.end(), {1, 0}); // Update, Idle
    }
    t_.clock(tms, Bits(tms.size(), 0), &tdo);
    if (tdo.size() != tms.size())
        throw TransportError("adapter returned a wrong number of TDO bits");
    std::vector<Bits> out;
    for (size_t i = 0; i < count; ++i) {
        const auto at = tdo.begin() + long(i * (length + ExtraClocks) + 3);
        out.emplace_back(at, at + long(length));
    }
    return out;
}

Bits Tap::shift(const Bits &tdi, bool ir)
{
    if (tdi.empty())
        return {};
    const Bits head = ir ? Bits{1, 1, 0, 0} : Bits{1, 0, 0};
    Bits tms = head;
    Bits out = Bits(head.size(), 1);
    tms.insert(tms.end(), tdi.size(), 0);
    tms.back() = 1; // the last bit is shifted while leaving Shift
    out.insert(out.end(), tdi.begin(), tdi.end());
    tms.insert(tms.end(), {1, 0}); // Update, Idle
    out.insert(out.end(), {1, 1});

    Bits tdo;
    t_.clock(tms, out, &tdo);
    if (tdo.size() != tms.size())
        throw TransportError("adapter returned a wrong number of TDO bits");
    return Bits(tdo.begin() + long(head.size()), tdo.begin() + long(head.size() + tdi.size()));
}

} // namespace properprobe
