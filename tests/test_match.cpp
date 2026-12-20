// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "match.h"
#include "simchain.h"

#include <gtest/gtest.h>

using namespace properprobe;

struct MatchTest : testing::Test {
    Bsdl alpha = loadBsdl(TEST_DATA "/alpha.bsd");
    SimChain sim;
    Chain chain{sim};

    // Like alpha, but with more cells, as STM32L1 and STM32F1 share an IDCODE.
    std::shared_ptr<const Bsdl> variant(int more)
    {
        auto b = std::make_shared<Bsdl>(alpha);
        for (int i = 0; i < more; ++i)
            b->cells.push_back(b->cells.back());
        b->boundaryLength += more;
        return b;
    }
    void connect(int devices)
    {
        for (int i = 0; i < devices; ++i)
            sim.add(variant(0)).boundary = {1, 0, 1, 1, 0, 0, 1, 0, 1, 1};
        chain.detect();
    }
    void TearDown() override { EXPECT_FALSE(sim.extestSeen()) << "EXTEST must never be loaded"; }
};

TEST_F(MatchTest, PicksTheFileWithTheRightLength)
{
    connect(2);
    const BsdlList files{variant(3), variant(0), variant(1)};
    const auto m = matchBsdl(chain, {files, files});
    for (size_t i = 0; i < 2; ++i) {
        EXPECT_EQ(m[i].status, MatchStatus::Unique);
        EXPECT_EQ(m[i].index, 1);
        EXPECT_TRUE(m[i].measured);
        EXPECT_EQ(chain.devices()[i].bsdl, files[1]);
    }
    EXPECT_EQ(chain.sample().status, SampleStatus::Ok);
}

TEST_F(MatchTest, ReportsSeveralAndWrongFiles)
{
    connect(1);
    auto m = matchBsdl(chain, {{variant(2), variant(0), variant(0)}});
    EXPECT_EQ(m[0].status, MatchStatus::Several);
    EXPECT_EQ(m[0].index, 1);
    for (int more : {1, 40}) {
        m = matchBsdl(chain, {{variant(more)}});
        EXPECT_EQ(m[0].status, MatchStatus::Wrong);
        EXPECT_EQ(m[0].index, -1);
        EXPECT_FALSE(chain.devices()[0].bsdl);
    }
    EXPECT_EQ(matchBsdl(chain, {{}})[0].status, MatchStatus::None);
}

TEST_F(MatchTest, FindsChipThatIsLongerThanItsFile)
{
    sim.add(variant(5)).boundary = Bits(15, 1);
    chain.detect();
    EXPECT_EQ(matchBsdl(chain, {{variant(0)}})[0].status, MatchStatus::Wrong);
}

// A foreign opcode could be EXTEST on this chip.
TEST_F(MatchTest, LoadsNothingIfTheFilesDisagree)
{
    connect(1);
    auto other = std::make_shared<Bsdl>(alpha);
    for (auto &[name, codes] : other->opcodes)
        if (name.rfind("SAMPLE", 0) == 0)
            codes = {std::string(size_t(alpha.irLength), '0')};
    ASSERT_NE(other->sampleOpcode(), alpha.sampleOpcode());
    const long before = sim.clocks();
    const auto m = matchBsdl(chain, {{variant(0), other}});
    EXPECT_EQ(m[0].status, MatchStatus::Conflict);
    EXPECT_EQ(m[0].index, -1);
    EXPECT_EQ(sim.clocks(), before);
}

TEST_F(MatchTest, KeepsTheFileIfNothingCanBeMeasured)
{
    connect(3); // two devices without a file: their IR lengths stay unknown
    const auto m = matchBsdl(chain, {{variant(0)}, {}, {}});
    EXPECT_EQ(m[0].status, MatchStatus::Unique);
    EXPECT_EQ(m[0].index, 0);
    EXPECT_FALSE(m[0].measured);
}

TEST_F(MatchTest, RecoversWhenAWrongFileIsRemoved)
{
    connect(2);
    auto wrong = std::make_shared<Bsdl>(alpha);
    ++wrong->irLength;
    chain.assign(1, variant(0));
    chain.assign(0, wrong);
    EXPECT_EQ(chain.sample().status, SampleStatus::Lost);
    chain.assign(0, nullptr);
    EXPECT_EQ(chain.devices()[0].irLength, alpha.irLength);
    EXPECT_EQ(chain.sample().status, SampleStatus::Ok);
}
