// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fake_stm32.h"

#include <gtest/gtest.h>

using namespace properprobe;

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
