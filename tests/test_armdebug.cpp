// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "armdebug.h"

#include <gtest/gtest.h>

#include <map>

using namespace properprobe;

namespace {

// Debug port (IR 4, nearest to TDO) and boundary scan TAP (IR 5) of an STM32F103.
class FakeStm32 : public Transport {
public:
    std::map<uint32_t, uint32_t> memory;
    uint32_t ramEnd = 0x20005000, control = 0, csw = 0, tar = 0, result = 0;
    bool locked = false, powered = false;
    int writesToMemory = 0, waits = 0;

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
            if ((flash && !locked) || ram || memory.count(tar))
                result = memory.count(tar) ? memory[tar] : tar ^ 0x5555;
            else
                control |= 0x20;
            if (csw & 0x10)
                tar = (tar & ~0x3ffu) | ((tar + 4) & 0x3ff);
        } else if (reg == 12) {
            ++writesToMemory;
        }
    }
    TapState state_ = TapState::Reset;
    int dp_ = 0xe, bs_ = 1, scans_ = 0;
    bool waiting_ = false;
    Bits reg_;
};

} // namespace

TEST(ArmDebug, ReadsProtectionAndMemory)
{
    FakeStm32 chip;
    chip.memory = {{0xe0042000, 0x20036410}, {0x4002201c, 0x03fffffc}, {0x40022020, 0xffffffff}, {0x1ffff7e0, 0xffff0080}};
    Chain chain(chip);
    chain.detect();
    ASSERT_EQ(chain.devices().size(), 2u);
    EXPECT_EQ(stm32F1DebugPort(chain.devices(), 1), 0);
    EXPECT_EQ(stm32F1DebugPort(chain.devices(), 0), -1);
    // The lengths normally come from the BSDL file.
    chain.setIrLength(0, 4);
    chain.setIrLength(1, 5);

    Stm32F1Info i = readStm32F1(chain, 1);
    EXPECT_FALSE(i.readProtected());
    EXPECT_EQ(i.flashKb, 128);
    EXPECT_EQ(i.ramKb, 20);
    EXPECT_FALSE(chip.powered); // switched off again
    {
        ArmDebug debug(chain, 0);
        const auto words = debug.read(0x200003f0, 600); // over two 1 KB borders
        ASSERT_EQ(words.size(), 600u);
        for (uint32_t k = 0; k < 600; ++k)
            ASSERT_EQ(words[k], (0x200003f0 + 4 * k) ^ 0x5555);
    }
    EXPECT_GT(chip.waits, 10);

    chip.locked = true;
    chip.memory[0x4002201c] = 0x03fffffe;
    i = readStm32F1(chain, 1);
    EXPECT_TRUE(i.readProtected());
    ArmDebug debug(chain, 0);
    EXPECT_THROW(debug.read(0x08000000, 4), DebugError);
    EXPECT_EQ(debug.read(0x20000000), 0x20000000u ^ 0x5555); // goes on after an error
    EXPECT_EQ(chip.writesToMemory, 0);
}
