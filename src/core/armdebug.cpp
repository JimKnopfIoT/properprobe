// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "armdebug.h"

#include "match.h"

#include <algorithm>

namespace properprobe {
namespace {

// ARM Debug Interface v5, JTAG-DP
constexpr uint8_t DpAccess = 0xa, ApAccess = 0xb;
constexpr int CtrlStat = 0x4, Select = 0x8, ReadBuffer = 0xc; // DP
constexpr int ControlWord = 0x0, Address = 0x4, Data = 0xc;   // MEM-AP
constexpr uint32_t PowerUp = 0x50000000, PoweredUp = 0xa0000000;
constexpr uint32_t ClearErrors = 0x32, StickyError = 0x20;
constexpr int AckWait = 1, AckOk = 2;

} // namespace

ArmDebug::ArmDebug(Chain &chain, size_t port) : chain_(chain), port_(port)
{
    if (port >= chain.devices().size() || chain.devices()[port].irLength != 4)
        throw DebugError("no ARM debug port");
    keepOn_ = (get(false, CtrlStat) & PowerUp) == PowerUp;
    put(false, CtrlStat, PowerUp | ClearErrors);
    for (int i = 0; (get(false, CtrlStat) & PoweredUp) != PoweredUp; ++i)
        if (i == 100)
            throw DebugError("the debug unit does not switch on");
    put(false, Select, 0);
    put(true, ControlWord, 0x23000002); // words, no increment, privileged data
    check();
}

ArmDebug::~ArmDebug()
{
    try {
        put(false, CtrlStat, keepOn_ ? PowerUp | ClearErrors : ClearErrors);
        get(false, CtrlStat);
    } catch (const std::exception &) {
        // The adapter is gone, or the chip has no power.
    }
    chain_.disarm();
}

uint32_t ArmDebug::read(uint32_t address)
{
    put(true, Address, address);
    const uint32_t v = get(true, Data);
    check();
    return v;
}

std::vector<uint32_t> ArmDebug::read(uint32_t address, size_t words)
{
    std::vector<uint32_t> out;
    put(true, ControlWord, 0x23000012); // the address counts up
    while (out.size() < words) {
        // The counter only works within 1 KB.
        const uint32_t at = address + uint32_t(out.size() * 4);
        const size_t n = std::min(words - out.size(), size_t((1024 - at % 1024) / 4));
        put(true, Address, at);
        transfer(true, true, Data, 0);
        for (size_t i = 1; i < n; ++i)
            out.push_back(transfer(true, true, Data, 0));
        out.push_back(transfer(false, true, ReadBuffer, 0));
        check();
    }
    put(true, ControlWord, 0x23000002);
    return out;
}

void ArmDebug::check()
{
    if (get(false, CtrlStat) & StickyError) {
        put(false, CtrlStat, PowerUp | ClearErrors);
        throw DebugError("the chip refuses the access");
    }
}

void ArmDebug::select(uint8_t instruction)
{
    if (instruction_ == instruction)
        return;
    Bits ir;
    for (size_t i = 0; i < chain_.devices().size(); ++i)
        for (int b = 0; b < chain_.devices()[i].irLength; ++b)
            ir.push_back(i == port_ ? (instruction >> b) & 1 : 1); // the others: BYPASS
    chain_.disarm();
    chain_.tap().shiftIr(ir);
    instruction_ = instruction;
}

// Returns the result of the transfer before this one.
uint32_t ArmDebug::transfer(bool ap, bool read, int reg, uint32_t value)
{
    select(ap ? ApAccess : DpAccess);
    Bits dr(port_, 0); // BYPASS bits nearer to TDO
    dr.push_back(read);
    dr.push_back((reg >> 2) & 1);
    dr.push_back((reg >> 3) & 1);
    for (int i = 0; i < 32; ++i)
        dr.push_back((value >> i) & 1);
    dr.insert(dr.end(), chain_.devices().size() - port_ - 1, 0);
    for (int tries = 0; tries < 100; ++tries) {
        const Bits out = chain_.tap().shiftDr(dr);
        int ack = 0;
        uint32_t v = 0;
        for (size_t i = 0; i < 3; ++i)
            ack |= (out[port_ + i] ? 1 : 0) << i;
        for (size_t i = 0; i < 32; ++i)
            v |= uint32_t(out[port_ + 3 + i] ? 1 : 0) << i;
        if (ack == AckOk)
            return v;
        if (ack != AckWait)
            break;
    }
    throw DebugError("the debug port does not answer");
}

uint32_t ArmDebug::get(bool ap, int reg)
{
    transfer(ap, true, reg, 0);
    return transfer(false, true, ReadBuffer, 0);
}

void ArmDebug::put(bool ap, int reg, uint32_t value) { transfer(ap, false, reg, value); }

int stm32F1DebugPort(const std::vector<Device> &devices, size_t device)
{
    if (device == 0 || device >= devices.size() || !devices[device].idcode || !devices[device - 1].idcode
        || !isArmDebugPort(*devices[device - 1].idcode))
        return -1;
    // Low, medium, high, XL density, connectivity and value lines
    static constexpr uint32_t known[]{0x06412041, 0x06410041, 0x06414041, 0x06430041, 0x06418041, 0x06420041, 0x06428041};
    const uint32_t id = *devices[device].idcode & 0x0fffffff;
    return std::find(std::begin(known), std::end(known), id) == std::end(known) ? -1 : int(device) - 1;
}

Stm32F1Info readStm32F1(Chain &chain, size_t device)
{
    const int port = stm32F1DebugPort(chain.devices(), device);
    if (port < 0)
        throw DebugError("only for STM32F1 chips");
    ArmDebug d(chain, size_t(port));
    Stm32F1Info i;
    i.deviceId = d.read(0xe0042000);
    // The same number is part of the IDCODE.
    if ((i.deviceId & 0xfff) != ((*chain.devices()[device].idcode >> 12) & 0xfff))
        throw DebugError("the chip reports an unexpected type");
    i.options = d.read(0x4002201c);
    i.writeProtection = d.read(0x40022020);
    try {
        const int kb = int(d.read(0x1ffff7e0) & 0xffff);
        i.flashKb = kb >= 8 && kb <= 1024 ? kb : 0;
    } catch (const DebugError &) {
        // unknown
    }
    for (int kb : {96, 80, 64, 48, 32, 24, 20, 16, 10, 8, 6, 4})
        try {
            d.read(0x20000000 + uint32_t(kb) * 1024 - 4);
            i.ramKb = kb;
            break;
        } catch (const DebugError &) {
            // there is no memory, try less
        }
    return i;
}

} // namespace properprobe
