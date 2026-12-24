// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "corecontrol.h"

#include <algorithm>
#include <chrono>
#include <thread>

namespace properprobe {
namespace {

// ARMv7-M
constexpr uint32_t VectorTable = 0xe000ed08, ResetControl = 0xe000ed0c;
constexpr uint32_t HaltControl = 0xe000edf0, RegisterSelect = 0xe000edf4, RegisterData = 0xe000edf8, Monitor = 0xe000edfc;
constexpr uint32_t HaltKey = 0xa05f0000, DebugEnable = 1, HaltRequest = 2;
constexpr uint32_t RegisterReady = 1u << 16, Halted = 1u << 17, Lockup = 1u << 19, WasReset = 1u << 25;
constexpr uint32_t SystemReset = 0x05fa0004, CatchReset = 1;
constexpr int Msp = 17;
// STM32F1: the watchdogs stand still while the processor is halted.
constexpr uint32_t DebugConfig = 0xe0042004, FreezeWatchdogs = 0x300;

void pause() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }

} // namespace

CoreControl::CoreControl(Chain &chain, size_t port) : ArmDebug(chain, port) { keepOn_ = true; }

void CoreControl::store(uint32_t address, uint32_t value)
{
    put(true, 0x4, address);
    put(true, 0xc, value);
    check();
}

void CoreControl::write(uint32_t address, const std::vector<uint32_t> &words)
{
    put(true, 0x0, 0x23000012); // the address counts up
    for (size_t i = 0; i < words.size(); ++i) {
        const uint32_t at = address + uint32_t(i * 4);
        if (i == 0 || at % 1024 == 0) // the counter only works within 1 KB
            put(true, 0x4, at);
        put(true, 0xc, words[i]);
    }
    check();
    put(true, 0x0, 0x23000002);
}

CoreControl::Status CoreControl::status()
{
    const uint32_t v = read(HaltControl);
    return {(v & DebugEnable) != 0, (v & Halted) != 0, (v & Lockup) != 0, (v & WasReset) != 0};
}

void CoreControl::halt()
{
    store(HaltControl, HaltKey | DebugEnable | HaltRequest);
    for (int i = 0; i < 100; ++i, pause())
        if (status().halted)
            return;
    throw DebugError("the processor does not halt");
}

void CoreControl::resume() { store(HaltControl, HaltKey | DebugEnable); }

void CoreControl::reset(bool halt)
{
    store(Monitor, halt ? CatchReset : 0);
    status(); // forgets older resets
    put(true, 0x4, ResetControl);
    put(true, 0xc, SystemReset);
    bool seen = false;
    for (int i = 0; i < 200; ++i, pause()) {
        try {
            const Status s = status();
            seen |= s.wasReset;
            if (seen && (s.halted || !halt))
                return;
        } catch (const DebugError &) {
            // no access during the reset
        }
    }
    throw DebugError(seen ? "the processor does not halt after the reset" : "the chip does not reset");
}

void CoreControl::resetAndHalt()
{
    store(HaltControl, HaltKey | DebugEnable | HaltRequest);
    reset(true);
}

void CoreControl::restart()
{
    reset(false);
    letGo();
}

void CoreControl::letGo()
{
    store(Monitor, 0);
    store(HaltControl, HaltKey);
    keepOn_ = false;
}

uint32_t CoreControl::coreRegister(int number)
{
    store(RegisterSelect, uint32_t(number));
    for (int i = 0; i < 100; ++i)
        if (read(HaltControl) & RegisterReady)
            return read(RegisterData);
    throw DebugError("the processor does not hand out its registers");
}

void CoreControl::setCoreRegister(int number, uint32_t value)
{
    store(RegisterData, value);
    store(RegisterSelect, 1u << 16 | uint32_t(number));
    for (int i = 0; i < 100; ++i)
        if (read(HaltControl) & RegisterReady)
            return;
    throw DebugError("the processor does not take over its registers");
}

void CoreControl::start(uint32_t base, uint32_t stack, uint32_t entry)
{
    store(VectorTable, base);
    setCoreRegister(Msp, stack);
    setCoreRegister(14, 0xffffffff);
    setCoreRegister(15, entry & ~1u);
    setCoreRegister(16, 0x01000000); // Thumb
    store(Monitor, 0);
    status();
    resume();
}

Running whatRuns(Chain &chain, size_t device)
{
    ArmDebug debug(chain, size_t(stm32F1DebugPort(chain.devices(), device)));
    const uint32_t v = debug.read(HaltControl), table = debug.read(VectorTable);
    Running r{false, (v & Halted) != 0, (v & Lockup) != 0};
    // A program in flash may move its table to RAM too, but starts in flash.
    if (table >> 28 == 2)
        r.fromRam = debug.read(table + 4) >> 28 == 2;
    return r;
}

void runFromRam(Chain &chain, size_t device, const RamImage &image, const std::function<void(double)> &progress)
{
    const Stm32F1Info info = readStm32F1(chain, device);
    if (info.readProtected())
        throw DebugError("the chip is read protected");
    if (info.ramKb == 0)
        throw DebugError("the size of the RAM is unknown");
    checkFits(image, size_t(info.ramKb) * 1024);

    CoreControl core(chain, size_t(stm32F1DebugPort(chain.devices(), device)));
    try {
        core.resetAndHalt();
        const uint32_t config = core.read(DebugConfig);
        core.write(DebugConfig, {config | FreezeWatchdogs});
        constexpr size_t Block = 256;
        for (int pass = 0; pass < 2; ++pass)
            for (size_t i = 0; i < image.words.size(); i += Block) {
                const auto from = image.words.begin() + long(i);
                const std::vector<uint32_t> part(from, from + long(std::min(Block, image.words.size() - i)));
                const uint32_t at = image.base + uint32_t(i * 4);
                if (pass == 0)
                    core.write(at, part);
                else if (core.read(at, part.size()) != part)
                    throw DebugError("the RAM does not hold the program");
                if (progress)
                    progress((double(pass) + double(i + part.size()) / double(image.words.size())) / 2);
            }
        core.write(DebugConfig, {config});
        core.start(image.base, image.stack(), image.entry());
    } catch (const DebugError &) {
        try {
            core.restart();
        } catch (const DebugError &) {
            try {
                core.letGo(); // at least it must not stand still
            } catch (const DebugError &) {
                // the first problem says more
            }
        }
        throw;
    }
}

} // namespace properprobe
