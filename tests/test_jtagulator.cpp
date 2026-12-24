// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "chain.h"
#include "jtagulator.h"
#include "simchain.h"
#include "tap.h"

#include <gtest/gtest.h>

using namespace properprobe;

namespace {

struct Bench {
    explicit Bench(int noise = 0)
    {
        auto s = std::make_unique<SimJtagulator>();
        s->noise = noise;
        sim = s.get();
        device = std::make_unique<Jtagulator>(std::move(s));
    }
    SimJtagulator *sim;
    std::unique_ptr<Jtagulator> device;
};

} // namespace

TEST(Jtagulator, FindsThePins)
{
    Bench b;
    EXPECT_EQ(b.device->version(), "1.12");
    b.device->setVoltage(3.3);
    double last = 0;
    const auto found = b.device->search(0, 23, [&](double p) { EXPECT_GE(p, last); last = p; return true; });
    EXPECT_GT(last, 0.9);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0], (JtagPins{-1, 9, 6, 13}));
    EXPECT_EQ(b.device->findTdi(found[0], 0, 23), 2);
    EXPECT_EQ(b.device->findTdi(found[0], 3, 23), -1);
    const PinReport r = b.device->judge(found[0], 10);
    ASSERT_EQ(r.ids.size(), 2u);
    EXPECT_EQ(r.ids[0].id, 0x3ba00477u);
    EXPECT_EQ(r.ids[1].id, 0x16410041u);
    EXPECT_TRUE(r.reliable());
    EXPECT_TRUE(b.device->search(10, 23).empty());
}

TEST(Jtagulator, ToldApartGoodAndBadWiring)
{
    Bench some(3);
    some.device->setVoltage(1.8);
    PinReport r = some.device->judge({2, 9, 6, 13}, 9);
    ASSERT_FALSE(r.ids.empty());
    EXPECT_EQ(r.ids[0].id, 0x3ba00477u);
    EXPECT_EQ(r.ids[0].votes, 6);
    EXPECT_FALSE(r.reliable());

    // As measured with long wires: always the same wrong value.
    Bench always(1);
    always.device->setVoltage(3.3);
    r = always.device->judge({2, 9, 6, 13}, 5);
    ASSERT_FALSE(r.ids.empty());
    EXPECT_EQ(r.ids[0].id, 0x01b00037u);
    EXPECT_EQ(always.device->findTdi({-1, 9, 6, 13}, 0, 23), 2); // chips counted, data wrong
}

TEST(Jtagulator, FindsChipsWithoutId)
{
    Bench b;
    b.sim->ids.clear();
    b.sim->chips = 3;
    b.device->setVoltage(3.3);
    EXPECT_TRUE(b.device->search(0, 23).empty());
    double last = 0;
    const auto found = b.device->searchBypass(2, 13, [&](double p) { EXPECT_GE(p, last); last = p; return true; });
    EXPECT_GT(last, 0.9);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0], (JtagPins{2, 9, 6, 13}));
    EXPECT_EQ(b.device->testBypass(found[0]), 3);
    EXPECT_EQ(b.device->testBypass({3, 9, 6, 13}), -1);
    EXPECT_TRUE(b.device->searchBypass(3, 13).empty());
    EXPECT_NEAR(Jtagulator::bypassSeconds(0, 7), 77, 1);
}

TEST(Jtagulator, FindsSwd)
{
    Bench b;
    b.device->setVoltage(3.3);
    EXPECT_EQ(b.device->search(0, 23).size(), 1u);
    const auto found = b.device->searchSwd(0, 23);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0], (SwdPins{6, 13}));
    const PinReport r = b.device->judge(found[0], 10);
    EXPECT_TRUE(r.reliable());
    ASSERT_EQ(r.ids.size(), 1u);
    EXPECT_EQ(r.ids[0].id, 0x1ba01477u);
    EXPECT_TRUE(b.device->search(0, 23).empty()); // the chip was switched, as seen on an STM32F103

    Bench none;
    none.sim->swd = false;
    none.device->setVoltage(3.3);
    EXPECT_TRUE(none.device->searchSwd(0, 23).empty());
    EXPECT_EQ(none.device->search(0, 23).size(), 1u);
}

TEST(Jtagulator, FindsUart)
{
    Bench b;
    b.device->setVoltage(3.3);
    auto found = b.device->listenUart(0, 23, 10);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0], (UartPins{16, -1, 115200}));
    std::string sample;
    found[0].rxd = b.device->findRxd(found[0], 0, 23, &sample);
    EXPECT_EQ(found[0].rxd, 19);
    EXPECT_NE(sample.find("uptime"), std::string::npos);

    b.device->openTerminal(found[0]);
    b.device->send("a\x18" "b\r"); // must not end it
    std::string s;
    for (int i = 0; i < 10; ++i)
        s += b.device->receive(10);
    EXPECT_NE(s.find("ab\r\nlogin: "), std::string::npos);
    b.device->closeTerminal();
    EXPECT_EQ(b.device->search(0, 23).size(), 1u); // usable for the rest again
    EXPECT_THROW(b.device->openTerminal({16, 19, 921600}), TransportError);
}

TEST(Jtagulator, ListensInVain)
{
    Bench b;
    b.sim->chatty = false;
    b.device->setVoltage(3.3);
    EXPECT_TRUE(b.device->listenUart(0, 23, 0.3).empty());
    EXPECT_EQ(b.device->findRxd({16, -1, 115200}, 0, 15), -1);
}

TEST(Jtagulator, WorksAsAdapter)
{
    SimChain board;
    const auto bsdl = std::make_shared<Bsdl>(loadBsdl(TEST_DATA "/alpha.bsd"));
    board.add(bsdl).boundary[3] = 1;
    board.add(bsdl);
    auto sim = std::make_unique<SimJtagulator>();
    sim->chain = &board;
    SimJtagulator &device = *sim;
    {
        const auto t = openJtagulator(std::move(sim), 3.3, device.pins);
        Chain chain(*t);
        chain.detect();
        ASSERT_EQ(chain.devices().size(), 2u);
        chain.assign(0, bsdl);
        chain.assign(1, bsdl);
        chain.arm();
        const Sample s = chain.sample();
        ASSERT_EQ(s.status, SampleStatus::Ok);
        EXPECT_EQ(s.boundary[0], board.device(0).boundary);
        Bits out;
        t->clock(Bits(5000, 0), Bits(5000, 0), &out); // in several parts
        EXPECT_EQ(out.size(), 5000u);
    }
    EXPECT_EQ(jtagulatorAddress("A1", 1.8, {0, 22, 7, 11}), "A1@1.8:0,22,7,11");
    EXPECT_THROW(openJtagulator("A1"), TransportError);
}

TEST(Jtagulator, CanBeStopped)
{
    Bench b;
    b.device->setVoltage(3.3);
    int calls = 0;
    EXPECT_TRUE(b.device->search(0, 23, [&](double) { return ++calls < 5; }).empty());
    EXPECT_LT(calls, 20);
    EXPECT_EQ(b.device->readIds({2, 9, 6, 13}).size(), 2u); // still usable
}

TEST(Jtagulator, RefusesNonsense)
{
    Bench b;
    EXPECT_THROW(b.device->setVoltage(5), TransportError);
    EXPECT_THROW(b.device->search(0, 1), TransportError);
    EXPECT_THROW(b.device->search(0, 24), TransportError);
    EXPECT_TRUE(b.device->search(0, 23).empty()); // no voltage yet
    auto mute = std::make_unique<SimJtagulator>();
    mute->silent = true;
    EXPECT_THROW(Jtagulator(std::move(mute)), TransportError);
}
