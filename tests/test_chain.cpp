// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "chain.h"
#include "simchain.h"

#include <gtest/gtest.h>

using namespace properprobe;

static std::shared_ptr<const Bsdl> load(const char *n)
{
    return std::make_shared<Bsdl>(loadBsdl(std::string(TEST_DATA "/") + n));
}

struct ChainTest : testing::Test {
    std::shared_ptr<const Bsdl> alpha = load("alpha.bsd"), beta = load("beta.bsd");
    SimChain sim;
    Chain chain{sim};

    void threeDevices()
    {
        sim.add(alpha).boundary = {1, 0, 1, 1, 0, 0, 1, 0, 1, 1};
        sim.add(beta).boundary = {0, 1};
        sim.add(alpha).boundary = {0, 1, 1, 0, 1, 0, 0, 1, 1, 0};
        chain.detect();
    }
    void TearDown() override { EXPECT_FALSE(sim.extestSeen()) << "EXTEST must never be loaded"; }
};

TEST_F(ChainTest, DetectsMixedChain)
{
    threeDevices();
    ASSERT_EQ(chain.devices().size(), 3u);
    EXPECT_EQ(chain.devices()[0].idcode, 0x020A10DDu);
    EXPECT_FALSE(chain.devices()[1].idcode); // BYPASS only
    EXPECT_EQ(chain.devices()[2].idcode, 0x020A10DDu);
    EXPECT_EQ(chain.totalIrLength(), 24);
}

TEST_F(ChainTest, SamplesAllDevices)
{
    threeDevices();
    chain.assign(0, alpha);
    chain.assign(1, beta);
    chain.assign(2, alpha);
    chain.arm();
    const Sample s = chain.sample();
    ASSERT_EQ(s.status, SampleStatus::Ok) << s.message;
    for (size_t i = 0; i < 3; ++i)
        EXPECT_EQ(s.boundary[i], sim.device(i).boundary) << i;
}

// Seen on a real STM32F103.
TEST_F(ChainTest, AcceptsChipThatCapturesItsLastInstruction)
{
    sim.add(alpha).boundary = {1, 0, 1, 1, 0, 0, 1, 0, 1, 1};
    sim.device(0).capturesInstruction = true;
    chain.detect();
    chain.assign(0, alpha);
    for (int i = 0; i < 2; ++i) {
        chain.arm(); // the second time SAMPLE is already loaded
        const Sample s = chain.sample();
        ASSERT_EQ(s.status, SampleStatus::Ok) << s.message;
        EXPECT_EQ(s.boundary[0], sim.device(0).boundary);
    }
}

// OpenWave assumes 10 IR bits here and would shift the neighbours' opcodes.
TEST_F(ChainTest, UnknownDeviceGoesToBypassWithMeasuredLength)
{
    threeDevices();
    chain.assign(0, alpha);
    chain.assign(2, alpha);
    EXPECT_EQ(chain.devices()[1].irLength, 4);
    chain.arm();
    EXPECT_EQ(sim.device(1).instruction, "BYPASS");
    const Sample s = chain.sample();
    ASSERT_EQ(s.status, SampleStatus::Ok) << s.message;
    EXPECT_EQ(s.boundary[0], sim.device(0).boundary);
    EXPECT_TRUE(s.boundary[1].empty());
    EXPECT_EQ(s.boundary[2], sim.device(2).boundary);
}

TEST_F(ChainTest, RefusesAmbiguousOrWrongIrLengths)
{
    threeDevices();
    chain.assign(0, alpha);
    EXPECT_THROW(chain.arm(), ChainError); // two unknown
    chain.assign(1, alpha);                // wrong file
    chain.assign(2, alpha);
    EXPECT_THROW(chain.arm(), ChainError);
}

TEST_F(ChainTest, ShiftsSafeValuesWhileSampling)
{
    sim.add(alpha);
    chain.detect();
    chain.assign(0, alpha);
    ASSERT_EQ(chain.sample().status, SampleStatus::Ok);
    EXPECT_EQ(sim.device(0).preload, (Bits{0, 0, 0, 1, 0, 0, 1, 0, 0, 0}));
}

// A brownout must never turn IDCODE bits into pin values.
TEST_F(ChainTest, DropsFrameAfterGlitch)
{
    threeDevices();
    chain.assign(0, alpha);
    chain.assign(1, beta);
    chain.assign(2, alpha);
    for (size_t victim = 0; victim < 3; ++victim) {
        ASSERT_EQ(chain.sample().status, SampleStatus::Ok);
        sim.glitch(victim);
        const Sample s = chain.sample();
        EXPECT_EQ(s.status, SampleStatus::Rearmed) << victim;
        EXPECT_TRUE(s.boundary.empty());
        const Sample next = chain.sample();
        ASSERT_EQ(next.status, SampleStatus::Ok) << next.message;
        EXPECT_EQ(next.boundary[victim], sim.device(victim).boundary);
    }
}

TEST_F(ChainTest, ReconnectsAfterPowerCycle)
{
    sim.add(alpha).boundary[0] = 1;
    chain.detect();
    chain.assign(0, alpha);
    ASSERT_EQ(chain.sample().status, SampleStatus::Ok);
    sim.setPower(false);
    for (int i = 0; i < 3; ++i) {
        const Sample s = chain.sample();
        EXPECT_EQ(s.status, SampleStatus::Lost);
        EXPECT_FALSE(s.message.empty());
    }
    sim.setPower(true);
    const Sample s = chain.sample();
    ASSERT_EQ(s.status, SampleStatus::Ok) << s.message;
    EXPECT_EQ(s.boundary[0], sim.device(0).boundary);
}

TEST_F(ChainTest, ReportsMissingTarget)
{
    EXPECT_THROW(chain.detect(), ChainError); // nothing connected
    sim.add(alpha);
    sim.setPower(false);
    EXPECT_THROW(chain.detect(), ChainError);
}

// Driving pins is the one case in which EXTEST is wanted.
struct ExtestTest : testing::Test {
    std::shared_ptr<const Bsdl> alpha = load("alpha.bsd"), beta = load("beta.bsd");
    SimChain sim;
    Chain chain{sim};

    void SetUp() override
    {
        sim.add(alpha).boundary = {1, 0, 1, 1, 0, 0, 1, 0, 1, 1};
        sim.add(beta).boundary = {0, 1};
        chain.detect();
        chain.assign(0, alpha);
        chain.assign(1, beta);
    }
    Bits drive() // takes over what the chip does now
    {
        const Sample s = chain.sample();
        EXPECT_EQ(s.status, SampleStatus::Ok) << s.message;
        return s.boundary.at(0);
    }
};

TEST_F(ExtestTest, TakesOverThePinsWithoutAJump)
{
    const Bits now = drive();
    chain.setDrive(0, now);
    chain.setMode(0, Mode::Extest);
    const Sample s = chain.sample();
    ASSERT_EQ(s.status, SampleStatus::Ok) << s.message;
    EXPECT_EQ(sim.device(0).instruction, "EXTEST");
    EXPECT_EQ(sim.device(1).instruction, "SAMPLE");
    EXPECT_EQ(sim.device(0).preload, now);
    EXPECT_TRUE(chain.driving());
}

TEST_F(ExtestTest, DrivesAPin)
{
    Bits d = drive();
    chain.setDrive(0, d);
    chain.setMode(0, Mode::Extest);
    d[2] = 1; // D(0) high
    d[3] = 0; // its driver on
    chain.setDrive(0, d);
    chain.sample();
    const Sample s = chain.sample();
    ASSERT_EQ(s.status, SampleStatus::Ok) << s.message;
    EXPECT_EQ(s.boundary[0][1], 1); // seen at the input
    d[2] = 0;
    chain.setDrive(0, d);
    chain.sample();
    EXPECT_EQ(chain.sample().boundary[0][1], 0);
}

TEST_F(ExtestTest, NoBurstsWhileDriving)
{
    chain.setDrive(0, drive());
    chain.setMode(0, Mode::Extest);
    chain.sample();
    EXPECT_THROW(chain.burst(0, 1, 1000), ChainError);
    EXPECT_THROW(chain.bursts({1}, 1000), ChainError);
    EXPECT_EQ(chain.findBurstSpeed(), 0);
}

TEST_F(ExtestTest, GivesThePinsBack)
{
    chain.setDrive(0, drive());
    chain.setMode(0, Mode::Extest);
    chain.sample();
    chain.setMode(0, Mode::Sample);
    EXPECT_NE(sim.device(0).instruction, "EXTEST"); // at once, not only with the next sample
    EXPECT_EQ(chain.sample().status, SampleStatus::Ok);
    EXPECT_EQ(sim.device(0).instruction, "SAMPLE");
    EXPECT_FALSE(chain.driving());

    chain.setMode(0, Mode::Extest);
    chain.sample();
    chain.release();
    EXPECT_NE(sim.device(0).instruction, "EXTEST");
    EXPECT_EQ(chain.devices()[0].mode, Mode::Sample);
}

TEST_F(ExtestTest, NeedsData)
{
    EXPECT_THROW(chain.setMode(0, Mode::Extest), ChainError);
    EXPECT_THROW(chain.setDrive(0, Bits(3, 0)), ChainError);
    EXPECT_FALSE(sim.extestSeen());
}

TEST_F(ExtestTest, AnotherFileEndsDriving)
{
    chain.setDrive(0, drive());
    chain.setMode(0, Mode::Extest);
    chain.sample();
    chain.assign(0, load("alpha.bsd"));
    EXPECT_NE(sim.device(0).instruction, "EXTEST");
    EXPECT_FALSE(chain.driving());
}

TEST_F(ExtestTest, LeavesADeviceOut)
{
    chain.setMode(0, Mode::Bypass);
    const Sample s = chain.sample();
    ASSERT_EQ(s.status, SampleStatus::Ok) << s.message;
    EXPECT_TRUE(s.boundary[0].empty());
    EXPECT_EQ(s.boundary[1], sim.device(1).boundary);
    EXPECT_EQ(sim.device(0).instruction, "BYPASS");
    EXPECT_FALSE(sim.extestSeen());
}
