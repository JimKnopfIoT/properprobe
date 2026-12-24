// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "corecontrol.h"
#include "fake_stm32.h"

#include <gtest/gtest.h>

namespace {

using File = std::vector<uint8_t>;

void add(File &f, uint32_t v, int bytes = 4)
{
    for (int i = 0; i < bytes; ++i)
        f.push_back(uint8_t(v >> (8 * i)));
}

File bin(uint32_t stack = 0x20005000, uint32_t entry = 0x20000009, int words = 700)
{
    File f;
    add(f, stack);
    add(f, entry);
    for (int i = 2; i < words; ++i)
        add(f, 0x11110000u + uint32_t(i));
    return f;
}

File elf(uint32_t address, const File &code)
{
    File f{0x7f, 'E', 'L', 'F', 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    add(f, 2, 2), add(f, 40, 2), add(f, 1), add(f, 0), add(f, 52), add(f, 0), add(f, 0);
    add(f, 52, 2), add(f, 32, 2), add(f, 1, 2), add(f, 0, 2), add(f, 0, 2), add(f, 0, 2);
    add(f, 1), add(f, 84), add(f, 0x20000000), add(f, address), add(f, uint32_t(code.size())), add(f, uint32_t(code.size())), add(f, 5), add(f, 4);
    f.insert(f.end(), code.begin(), code.end());
    return f;
}

ImageError::Kind problem(const File &f, size_t ram = 20 * 1024)
{
    try {
        checkFits(parseRamImage(f), ram);
    } catch (const ImageError &e) {
        return e.kind;
    }
    ADD_FAILURE() << "accepted";
    return ImageError::Damaged;
}

File text(const std::string &s) { return File(s.begin(), s.end()); }

struct CoreTest : testing::Test {
    FakeStm32 chip;
    Chain chain{chip};
    void SetUp() override
    {
        chip.memory = {{0xe0042000, 0x20036410}, {0xe0042004, 0}, {0x4002201c, 0x03fffffc}, {0x40022020, 0xffffffff}, {0x1ffff7e0, 0xffff0080}};
        chain.detect();
        chain.setIrLength(0, 4);
        chain.setIrLength(1, 5);
    }
};

} // namespace

TEST(RamImage, ReadsAllFormats)
{
    const RamImage a = parseRamImage(bin());
    EXPECT_EQ(a.format, "BIN");
    EXPECT_EQ(a.stack(), 0x20005000u);
    EXPECT_EQ(a.size(), 2800u);
    const RamImage b = parseRamImage(elf(0x20000000, bin()));
    EXPECT_EQ(b.format, "ELF");
    EXPECT_EQ(b.words, a.words);
    const RamImage c = parseRamImage(text(":020000042000DA\r\n:0C0000000050002009000020BEBEBEBE63\r\n:00000001FF\r\n"));
    EXPECT_EQ(c.format, "HEX");
    EXPECT_EQ(c.base, 0x20000000u);
    EXPECT_EQ(c.words, (std::vector<uint32_t>{0x20005000, 0x20000009, 0xbebebebe}));
}

TEST(RamImage, RefusesWhatCannotRun)
{
    EXPECT_EQ(problem(bin(0x20005000, 0x08000101)), ImageError::Flash);
    EXPECT_EQ(problem(elf(0x08000000, bin())), ImageError::Flash);
    EXPECT_EQ(problem(elf(0x40000000, bin())), ImageError::Elsewhere);
    EXPECT_EQ(problem(elf(0x20000100, bin())), ImageError::Vectors);
    EXPECT_EQ(problem(bin(0x20005000, 0x20000008)), ImageError::Vectors); // not Thumb
    EXPECT_EQ(problem(bin(0x20005000, 0x20004001)), ImageError::Vectors); // behind the program
    EXPECT_EQ(problem(bin(0x12345678)), ImageError::Vectors);
    EXPECT_EQ(problem(bin(0x20005004)), ImageError::TooLarge);
    EXPECT_EQ(problem(bin(0x20005000, 0x20000009, 6000)), ImageError::TooLarge);
    EXPECT_EQ(problem({}), ImageError::Damaged);
    EXPECT_EQ(problem(text(":020000042000DB\n:00000001FF\n")), ImageError::Damaged);
    EXPECT_EQ(problem(text(":020000042000DA\n")), ImageError::Damaged);
    const File whole = elf(0x20000000, bin());
    for (size_t n = 4; n < 90; ++n) // cut off anywhere
        EXPECT_EQ(problem(File(whole.begin(), whole.begin() + long(n))), ImageError::Damaged) << n;
}

TEST_F(CoreTest, RunsFromRamAndGoesBack)
{
    const RamImage image = parseRamImage(bin());
    double last = 0;
    runFromRam(chain, 1, image, [&](double p) { EXPECT_GT(p, last); last = p; });
    EXPECT_DOUBLE_EQ(last, 1);
    EXPECT_EQ(chip.resets, 1);
    EXPECT_TRUE(chip.debug);
    EXPECT_FALSE(chip.halted);
    EXPECT_TRUE(chip.powered);
    EXPECT_EQ(chip.vectors, 0x20000000u);
    EXPECT_EQ(chip.registers[15], 0x20000008u);
    EXPECT_EQ(chip.registers[17], 0x20005000u);
    EXPECT_EQ(chip.registers[16], 0x01000000u);
    EXPECT_EQ(chip.memory[0xe0042004], 0u); // the watchdogs work again
    for (size_t i = 0; i < image.words.size(); ++i)
        ASSERT_EQ(chip.memory[0x20000000 + uint32_t(i) * 4], image.words[i]);
    {
        CoreControl core(chain, 0);
        EXPECT_FALSE(core.status().wasReset);
        core.restart();
    }
    EXPECT_EQ(chip.resets, 2);
    EXPECT_EQ(chip.registers[15], 0x08000100u);
    EXPECT_FALSE(chip.debug);
    EXPECT_FALSE(chip.powered);
    for (const auto &[address, value] : chip.memory)
        EXPECT_FALSE(address >= 0x08000000 && address < 0x10000000) << "wrote to flash";
}

TEST_F(CoreTest, HaltsAndLetsGo)
{
    {
        CoreControl core(chain, 0);
        core.halt();
        core.setCoreRegister(3, 0x1234);
        EXPECT_EQ(core.coreRegister(3), 0x1234u);
    }
    EXPECT_TRUE(chip.halted);
    EXPECT_TRUE(chip.powered);
    EXPECT_FALSE(readStm32F1(chain, 1).readProtected()); // a query in between
    EXPECT_TRUE(chip.halted);
    EXPECT_TRUE(chip.powered);
    CoreControl(chain, 0).letGo();
    EXPECT_FALSE(chip.halted);
    EXPECT_FALSE(chip.powered);
}

TEST_F(CoreTest, ProblemsLeaveTheOldProgramRunning)
{
    const RamImage image = parseRamImage(bin());
    chip.badRam = true;
    EXPECT_THROW(runFromRam(chain, 1, image), DebugError);
    EXPECT_EQ(chip.resets, 2);
    EXPECT_FALSE(chip.halted);
    EXPECT_FALSE(chip.debug);

    chip.badRam = false;
    chip.ignoreReset = true;
    EXPECT_THROW(runFromRam(chain, 1, image), DebugError);
    EXPECT_FALSE(chip.halted);

    chip.ignoreReset = false;
    chip.memory[0x4002201c] = 0x03fffffe;
    chip.writesToMemory = 0;
    EXPECT_THROW(runFromRam(chain, 1, image), DebugError);
    EXPECT_EQ(chip.writesToMemory, 0);
}
