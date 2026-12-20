// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pins.h"

#include <gtest/gtest.h>

#include <fstream>
#include <random>

using namespace properprobe;

static Bsdl load(const char *n) { return loadBsdl(std::string(TEST_DATA "/") + n); }
static PinMap pin(const Bsdl &b, const std::string &port, const std::string &pkg = {})
{
    for (auto &p : buildPinMap(b, pkg))
        if (p.port == port)
            return p;
    throw std::runtime_error("no port " + port);
}

TEST(Bsdl, ReadsDevice)
{
    const Bsdl b = load("alpha.bsd");
    EXPECT_EQ(b.entity, "ALPHA");
    EXPECT_EQ(b.irLength, 10);
    EXPECT_EQ(b.sampleOpcode(), "0000000101");
    EXPECT_EQ(b.cells.size(), 10u);
    EXPECT_TRUE(b.warnings.empty());
    EXPECT_TRUE(b.matchesIdcode(0x020A10DD));
    EXPECT_TRUE(b.matchesIdcode(0xF20A10DD)); // version is X
    EXPECT_FALSE(b.matchesIdcode(0x020A20DD));
    EXPECT_FALSE(b.isForChip(0x020A20DD));
    Bsdl fixed = b;
    fixed.idcodes[0].replace(0, 4, "0001");
    EXPECT_FALSE(fixed.matchesIdcode(0x220A10DD));
    EXPECT_TRUE(fixed.isForChip(0x220A10DD)); // another revision
    fixed.idcodes.clear();
    EXPECT_TRUE(fixed.isForChip(0x020A20DD)); // cannot tell
}

TEST(Bsdl, MapsVectorPinsPerPackage)
{
    const Bsdl b = load("alpha.bsd");
    EXPECT_EQ(pin(b, "D(1)").pins, std::vector<std::string>{"2"}); // downto
    EXPECT_EQ(pin(b, "D(0)").pins, std::vector<std::string>{"3"});
    EXPECT_EQ(pin(b, "VCC(0)").pins, std::vector<std::string>{"7"});
    EXPECT_EQ(pin(b, "D(0)", "BGA16").pins, std::vector<std::string>{"B2"});
    EXPECT_FALSE(pin(b, "AUX").observable());
}

TEST(Bsdl, OldSampleNameAndUnorderedCells)
{
    const Bsdl b = load("beta.bsd");
    EXPECT_EQ(b.sampleOpcode(), "0010");
    EXPECT_EQ(b.cells[1].port, "A");
    EXPECT_EQ(pin(b, "Y").pins, std::vector<std::string>{"2"}); // only package
    EXPECT_FALSE(b.matchesIdcode(0));
}

TEST(Bsdl, DecodesOutputStates)
{
    const Bsdl b = load("alpha.bsd");
    Bits v(10, 0);
    v[1] = 1; // D(0) pin level
    v[2] = 1; // D(0) output data
    EXPECT_EQ(decodePin(b, pin(b, "D(0)"), v), (PinState{true, Drive::High}));
    v[3] = 1; // driver off
    EXPECT_EQ(decodePin(b, pin(b, "D(0)"), v), (PinState{true, Drive::Z}));
    EXPECT_EQ(decodePin(b, pin(b, "IRQ_N"), v), (PinState{std::nullopt, Drive::Low}));
    v[6] = 1; // open drain released
    EXPECT_EQ(decodePin(b, pin(b, "IRQ_N"), v), (PinState{std::nullopt, Drive::Weak1}));
    EXPECT_EQ(decodePin(b, pin(b, "BIDI"), v), (PinState{false, Drive::Pull0}));
    v[8] = v[9] = 1;
    EXPECT_EQ(decodePin(b, pin(b, "BIDI"), v), (PinState{true, Drive::High}));
}

TEST(Bsdl, AcceptsLatin1Comments)
{
    const Bsdl b = parseBsdl("-- M\xFCnchen\nentity X is attribute INSTRUCTION_LENGTH of X:entity is 2; end X;");
    EXPECT_EQ(b.irLength, 2);
    EXPECT_FALSE(b.warnings.empty()); // no SAMPLE
}

TEST(Bsdl, RejectsBrokenFiles)
{
    const std::string head = "entity X is port (A: in bit);\nattribute INSTRUCTION_LENGTH of X:entity is 2;\n";
    auto bad = [&](const std::string &body) { EXPECT_THROW(parseBsdl(head + body), BsdlError) << body; };
    EXPECT_THROW(parseBsdl(""), BsdlError);
    EXPECT_THROW(parseBsdl("hello"), BsdlError);
    bad("");
    bad("constant P : PIN_MAP_STRING := \"A:1; end X;");
    bad("attribute BOUNDARY_LENGTH of X:entity is 2; end X;");
    bad("attribute BOUNDARY_LENGTH of X:entity is 99999999999; end X;");
    bad("attribute INSTRUCTION_OPCODE of X:entity is \"SAMPLE (101)\"; end X;");
    bad("attribute BOUNDARY_LENGTH of X:entity is 1;"
        "attribute BOUNDARY_REGISTER of X:entity is \"1 (BC_1, A, input, X)\"; end X;");
    bad("attribute BOUNDARY_LENGTH of X:entity is 1;"
        "attribute BOUNDARY_REGISTER of X:entity is \"0 (BC_1, A, output3, X, 5, 0, Z)\"; end X;");
}

// Damaged files must give a result or a BsdlError, never a crash.
static void parseDamaged(const std::string &text)
{
    try {
        const Bsdl b = parseBsdl(text);
        const Bits v(b.cells.size(), 0);
        for (const auto &p : buildPinMap(b))
            decodePin(b, p, v);
    } catch (const BsdlError &) {
    }
}

static std::string readAlpha()
{
    std::ifstream f(TEST_DATA "/alpha.bsd", std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

TEST(Bsdl, SurvivesTruncation)
{
    const std::string text = readAlpha();
    ASSERT_FALSE(text.empty());
    for (size_t n = 0; n < text.size(); ++n)
        parseDamaged(text.substr(0, n));
}

TEST(Bsdl, SurvivesRandomDamage)
{
    const std::string text = readAlpha();
    ASSERT_FALSE(text.empty());
    const std::string chars = "();:,\"&=* \n019XA-";
    std::mt19937 rng(1);
    for (int i = 0; i < 5000; ++i) {
        std::string t = text;
        for (int k = 0; k < 3; ++k)
            t[rng() % t.size()] = chars[rng() % chars.size()];
        parseDamaged(t);
    }
}

TEST(Bsdl, ChoosesPackage)
{
    Bsdl b;
    EXPECT_EQ(choosePackage(b, "X"), "");
    b.packages["A"] = {};
    EXPECT_EQ(choosePackage(b, ""), "A");
    b.packages["B"] = {};
    EXPECT_EQ(choosePackage(b, ""), "");
    EXPECT_EQ(choosePackage(b, "B"), "B");
    b.defaultPackage = "A";
    EXPECT_EQ(choosePackage(b, ""), "A");
    EXPECT_EQ(choosePackage(b, "X"), "A");
}
