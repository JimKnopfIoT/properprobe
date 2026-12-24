// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "armdebug.h"

#include <atomic>
#include <map>

using namespace properprobe;

// Debug port (IR 4, nearest to TDO) and boundary scan TAP (IR 5) of an STM32F103.
class FakeStm32 : public Transport {
public:
    std::map<uint32_t, uint32_t> memory;
    uint32_t ramEnd = 0x20005000, control = 0, csw = 0, tar = 0, result = 0;
    bool locked = false, powered = false;
    int writesToMemory = 0, waits = 0;
    // The processor
    bool debug = false, halted = false, lockup = false, wasReset = false, catchReset = false;
    bool ignoreReset = false, badRam = false;
    int resets = 0;
    std::atomic<int> *after = nullptr; // is told at the end whether it still stands still
    ~FakeStm32() override
    {
        if (after)
            *after = halted;
    }
    uint32_t vectors = 0;
    std::map<int, uint32_t> registers;

    void reset()
    {
        ++resets;
        wasReset = true;
        lockup = false;
        halted = catchReset && debug;
        vectors = 0;
        registers = {{15, 0x08000100}};
    }

    void clock(const Bits &tms, const Bits &tdi, Bits *tdo) override
    {
        if (tdo)
            tdo->clear();
        for (size_t i = 0; i < tms.size(); ++i) {
            const bool shift = state_ == TapState::ShiftDr || state_ == TapState::ShiftIr;
            if (tdo)
                tdo->push_back(shift ? reg_.front() : 1);
            if (shift) {
                reg_.erase(reg_.begin());
                reg_.push_back(tdi[i]);
            }
            state_ = nextState(state_, tms[i]);
            if (state_ == TapState::Reset)
                dp_ = 0xe, bs_ = 1;
            else if (state_ == TapState::CaptureIr)
                reg_ = {1, 0, 0, 0, 1, 0, 0, 0, 0};
            else if (state_ == TapState::UpdateIr)
                dp_ = int(number(0, 4)), bs_ = int(number(4, 5));
            else if (state_ == TapState::CaptureDr)
                capture();
            else if (state_ == TapState::UpdateDr && (dp_ == 0xa || dp_ == 0xb) && !waiting_)
                access();
        }
    }

private:
    uint64_t number(size_t at, size_t n) const
    {
        uint64_t v = 0;
        for (size_t i = 0; i < n; ++i)
            v |= uint64_t(reg_[at + i]) << i;
        return v;
    }
    void push(uint64_t v, int n)
    {
        for (int i = 0; i < n; ++i)
            reg_.push_back((v >> i) & 1);
    }
    void capture()
    {
        reg_.clear();
        if (dp_ == 0xa || dp_ == 0xb) {
            waiting_ = ++scans_ % 7 == 0; // now and then the bus is not ready
            waits += waiting_;
            push(waiting_ ? 1 : 2, 3);
            push(waiting_ ? 0 : result, 32);
        } else {
            push(dp_ == 0xe ? 0x3ba00477 : 0, dp_ == 0xe ? 32 : 1);
        }
        push(bs_ == 1 ? 0x16410041 : 0, bs_ == 1 ? 32 : 1);
    }
    void access()
    {
        const bool read = reg_[0];
        const int reg = reg_[1] << 2 | reg_[2] << 3;
        const auto value = uint32_t(number(3, 32));
        if (dp_ == 0xa) {
            if (reg == 4 && !read) {
                powered = (value >> 28) == 5;
                if (value & 0x20)
                    control &= ~0x20u;
            } else if (reg == 4) {
                result = control | (powered ? 0xf0000000 : 0);
            }
        } else if (reg == 0 && !read) {
            csw = value;
        } else if (reg == 4 && !read) {
            tar = value;
        } else if (reg == 12 && read) {
            const bool flash = tar >= 0x08000000 && tar < 0x08020000, ram = tar >= 0x20000000 && tar < ramEnd;
            if (tar == 0xe000edf0) {
                memory[tar] = 0x10000u | debug | halted << 1 | halted << 17 | lockup << 19 | wasReset << 25;
                wasReset = false;
            }
            if (tar == 0xe000ed08)
                memory[tar] = vectors;
            if ((flash && !locked) || ram || memory.count(tar))
                result = memory.count(tar) ? memory[tar] : tar ^ 0x5555;
            else
                control |= 0x20;
            if (csw & 0x10)
                tar = (tar & ~0x3ffu) | ((tar + 4) & 0x3ff);
        } else if (reg == 12) {
            ++writesToMemory;
            store(value);
            if (csw & 0x10)
                tar = (tar & ~0x3ffu) | ((tar + 4) & 0x3ff);
        }
    }
    void store(uint32_t v)
    {
        if (tar == 0xe000edf0) {
            if (v >> 16 == 0xa05f)
                debug = v & 1, halted = debug && (v & 2);
        } else if (tar == 0xe000ed0c) {
            if (v == 0x05fa0004 && !ignoreReset)
                reset();
        } else if (tar == 0xe000edfc) {
            catchReset = v & 1;
        } else if (tar == 0xe000edf4) {
            if (!halted)
                return;
            if (v & 0x10000)
                registers[v & 0x1f] = memory[0xe000edf8];
            else
                memory[0xe000edf8] = registers[v & 0x1f];
        } else if (tar == 0xe000ed08) {
            vectors = v;
        } else if (tar >= 0x20000000 && tar >= ramEnd && tar < 0x30000000) {
            control |= 0x20;
        } else {
            memory[tar] = badRam && tar == 0x20000040 ? ~v : v;
        }
    }
    TapState state_ = TapState::Reset;
    int dp_ = 0xe, bs_ = 1, scans_ = 0;
    bool waiting_ = false;
    Bits reg_;
};
