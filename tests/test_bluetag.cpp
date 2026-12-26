// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "chain.h"
#include "simchain.h"
#include "sim_bluetag.h"

#include <gtest/gtest.h>

using namespace properprobe;

namespace {
BlueTag::Opener opener(SimBlueTag::State &s)
{
    return [&s] { return std::make_unique<SimBlueTag>(s); };
}
} // namespace

TEST(BlueTag, FindsThePins)
{
    SimBlueTag::State s;
    BlueTag b(opener(s)); // just plugged in
    EXPECT_EQ(b.version(), "2.1.2");
    double most = 0;
    auto f = b.searchJtag(4, [&](double p) { return most = p, true; });
    ASSERT_EQ(f.size(), 1u);
    EXPECT_EQ(f[0].jtag, s.pins);
    EXPECT_EQ(f[0].ids, s.ids);
    EXPECT_NEAR(most, 0.5333, 1e-6);
    f = b.searchSwd(16);
    ASSERT_EQ(f.size(), 1u);
    EXPECT_EQ(f[0].swd, s.swd);
    EXPECT_EQ(f[0].ids, std::vector<uint32_t>{0x3ba00477});

    s.pins.tdo = 9;
    EXPECT_TRUE(b.searchJtag(4).empty());
    EXPECT_EQ(b.searchJtag(10).size(), 1u); // two digits
    EXPECT_EQ(b.searchJtag(9).size(), 0u);
    EXPECT_THROW(b.searchJtag(3), TransportError);
    EXPECT_THROW(b.searchJtag(17), TransportError);
    EXPECT_EQ(BlueTag(opener(s)).version(), "2.1.2"); // already in the menu
}

TEST(BlueTag, CannotBeStopped)
{
    SimBlueTag::State s;
    s.stuck = true;
    BlueTag b(opener(s));
    EXPECT_TRUE(b.searchJtag(4, [](double) { return false; }).empty());
    EXPECT_THROW(b.searchJtag(4), TransportError);
}

TEST(BlueTag, WorksAsAdapter)
{
    SimChain board;
    const auto bsdl = std::make_shared<Bsdl>(loadBsdl(TEST_DATA "/alpha.bsd"));
    board.add(bsdl).boundary[3] = 1;
    board.add(bsdl);
    SimBlueTag::State s;
    s.chain = &board;
    for (int round = 0; round < 2; ++round) { // the second time it is an adapter already
        const auto t = openBlueTag(opener(s), 4);
        EXPECT_EQ(s.opened, 2 + round);
        Chain chain(*t);
        chain.detect();
        ASSERT_EQ(chain.devices().size(), 2u);
        chain.assign(0, bsdl);
        chain.assign(1, bsdl);
        chain.arm();
        const Sample got = chain.sample();
        ASSERT_EQ(got.status, SampleStatus::Ok);
        EXPECT_EQ(got.boundary[0], board.device(0).boundary);
        Bits out;
        t->clock(Bits(5000, 0), Bits(5000, 0), &out); // in several parts
        EXPECT_EQ(out.size(), 5000u);
    }
    opener(s)()->write(std::string("\x05\x00\xf0\x01", 4)); // cut off in the middle
    BlueTag b(opener(s));
    EXPECT_TRUE(b.version().empty());
    EXPECT_THROW(b.searchJtag(4), TransportError); // only after it was plugged in again
    s.corrected = true;
    EXPECT_EQ(b.searchJtag(4).size(), 1u);
}

TEST(BlueTag, NeedsAChip)
{
    SimBlueTag::State s;
    s.pins.tdi = 7;
    EXPECT_THROW(openBlueTag(opener(s), 4), TransportError);
    EXPECT_EQ(blueTagAddress({2, 3, 1, 0}), "2,3,1,0");
    EXPECT_THROW(openBlueTag("A1"), TransportError);
}

TEST(BlueTag, FindsAUartWithOurFirmware)
{
    SimBlueTag::State s;
    BlueTag b([&] { return std::make_unique<SimBlueTag>(s); });
    EXPECT_THROW(b.listenUart(0, 15, 5), TransportError);
    EXPECT_FALSE(b.searchJtag(4).empty()); // still usable
    s.corrected = true;
    EXPECT_TRUE(b.listenUart(0, 3, 0.3).empty());
    const auto found = b.listenUart(0, 7, 5);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0], (UartPins{4, -1, 115200}));
    EXPECT_EQ(b.findRxd(found[0], 0, 7), 5);
    b.openTerminal({4, 5, 115200});
    b.send("hello");
    EXPECT_EQ(b.receive(100), "hello");
    b.closeTerminal();
    EXPECT_FALSE(b.searchJtag(4).empty());
}
