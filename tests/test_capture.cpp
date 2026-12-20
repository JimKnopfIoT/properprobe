// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "capture.h"
#include "chain.h"
#include "bus.h"
#include "demoboard.h"
#include "trigger.h"

#include <cmath>

#include <gtest/gtest.h>

#include <sstream>

using namespace properprobe;

TEST(Capture, StoresOnlyChanges)
{
    Capture c;
    const int a = c.addTrack("dev0", "A");
    c.set(a, 1.0, Level::Low);
    c.set(a, 2.0, Level::Low);
    c.set(a, 3.0, Level::High);
    c.gap(4.0);
    c.set(a, 5.0, Level::Low);
    c.extend(6.0);
    EXPECT_EQ(c.tracks()[0].changes.size(), 4u);
    EXPECT_EQ(c.tracks()[0].transitions, 1u); // the gap does not count
    EXPECT_EQ(c.at(a, 0.5), Level::Gap);
    EXPECT_EQ(c.at(a, 2.9), Level::Low);
    EXPECT_EQ(c.at(a, 3.0), Level::High);
    EXPECT_EQ(c.at(a, 4.5), Level::Gap);
    EXPECT_EQ(c.at(a, 6.0), Level::Low);
    EXPECT_EQ(c.at(a, 6.1), Level::Gap);
    c.clear();
    EXPECT_TRUE(c.empty());
    EXPECT_EQ(c.tracks().size(), 1u);
}

TEST(Capture, TrimKeepsValues)
{
    Capture c;
    const int a = c.addTrack("", "A"), b = c.addTrack("", "B");
    c.set(a, 1, Level::Low);
    c.set(a, 2, Level::High);
    c.set(a, 3, Level::Low);
    c.set(b, 2.8, Level::High);
    c.extend(4);
    c.trim(0.5); // before the start: nothing happens
    EXPECT_EQ(c.begin(), 1);
    c.trim(2.5);
    EXPECT_EQ(c.begin(), 2.5);
    EXPECT_EQ(c.tracks()[0].changes.size(), 2u);
    EXPECT_EQ(c.at(a, 2.4), Level::Gap);
    EXPECT_EQ(c.at(a, 2.5), Level::High);
    EXPECT_EQ(c.at(a, 3.5), Level::Low);
    EXPECT_EQ(c.at(b, 2.6), Level::Gap);
    EXPECT_EQ(c.at(b, 2.9), Level::High);
    c.trim(100); // never beyond the end
    EXPECT_EQ(c.begin(), 4);
    EXPECT_EQ(c.at(a, 4), Level::Low);
}

TEST(Bus, Values)
{
    using L = Level;
    const auto text = [](const std::vector<Level> &l) { return toString(busValue(l)); };
    EXPECT_EQ(text({L::High, L::Low, L::High, L::Low, L::Weak1, L::Pull0}), "2A"); // 6 bits
    EXPECT_EQ(text({L::High, L::Low}), "2");
    EXPECT_EQ(text({L::Z, L::Z, L::Keeper}), "Z");
    EXPECT_EQ(text({L::High, L::Z, L::Z, L::Z, L::Z}), "1Z");
    EXPECT_EQ(text({L::High, L::Z, L::High, L::Z, L::Low}), "1X");
    EXPECT_EQ(text({L::High, L::Gap}), "–");
    EXPECT_EQ(text({}), "–");
    EXPECT_EQ(text(std::vector<Level>(64, L::High)), "FFFFFFFFFFFFFFFF");
    EXPECT_EQ(text(std::vector<Level>(64, L::Z)), "Z");
}

TEST(Bus, FollowsCapture)
{
    Capture c;
    const int a = c.addTrack("", "A"), b = c.addTrack("", "B");
    c.set(a, 1, Level::Low);
    c.set(b, 1, Level::High);
    c.set(a, 2, Level::High);
    c.set(b, 3, Level::Low);
    c.extend(4);
    const std::vector<int> bus{a, b};
    EXPECT_EQ(toString(busAt(c, bus, 0.5)), "–");
    EXPECT_EQ(toString(busAt(c, bus, 1)), "1");
    EXPECT_EQ(toString(busAt(c, bus, 2.5)), "3");
    EXPECT_EQ(toString(busAt(c, bus, 4)), "2");
    EXPECT_EQ(nextChange(c, bus, 0), 1);
    EXPECT_EQ(nextChange(c, bus, 1), 2);
    EXPECT_EQ(nextChange(c, bus, 2), 3);
    EXPECT_TRUE(std::isinf(nextChange(c, bus, 3)));
}

TEST(Bus, Patterns)
{
    using K = TriggerKind;
    const auto text = [](const char *s, int width) {
        const auto p = parseBusPattern(s, width);
        EXPECT_TRUE(!p || int(p->kinds.size()) == width);
        return p ? p->text : "";
    };
    EXPECT_EQ(text("2a", 8), "2A");
    EXPECT_EQ(text("0x2A", 8), "2A");
    EXPECT_EQ(text("A", 8), "0A");
    EXPECT_EQ(text("xA", 8), "XA");
    EXPECT_EQ(text("3F", 6), "3F");
    EXPECT_EQ(text("40", 6), ""); // too large
    EXPECT_EQ(text("123", 8), "");
    EXPECT_EQ(text("XX", 8), ""); // matches everything
    EXPECT_EQ(text("", 8), "");
    EXPECT_EQ(text("0x", 8), "");
    EXPECT_EQ(text("G1", 8), "");
    EXPECT_EQ(text("-1", 8), "");
    EXPECT_EQ(text("FFFFFFFFFFFFFFFF", 64), "FFFFFFFFFFFFFFFF");
    EXPECT_EQ(parseBusPattern("X1", 5)->kinds, (std::vector<K>{K::None, K::Low, K::Low, K::Low, K::High}));
    EXPECT_EQ(parseBusPattern("1X", 5)->kinds, (std::vector<K>{K::High, K::None, K::None, K::None, K::None}));
}

TEST(Bus, OrderAndName)
{
    using V = std::vector<int>;
    EXPECT_EQ(busOrder({"D(0)", "D(1)", "D(10)", "D(2)"}), (V{2, 3, 1, 0}));
    EXPECT_EQ(busName({"D(0)", "D(1)", "D(10)", "D(2)"}), "D");
    EXPECT_EQ(busOrder({"AD10_N", "AD11_N"}), (V{1, 0}));
    EXPECT_EQ(busName({"AD10_N", "AD11_N"}), "AD");
    EXPECT_EQ(busName({"P1_D0", "P1_D1"}), "P1_D");
    EXPECT_EQ(busOrder({"CS", "CLK", "MOSI"}), (V{0, 1, 2}));
    EXPECT_EQ(busName({"CS", "CLK", "MOSI"}), "");
    EXPECT_EQ(busOrder({"D0_P", "D1_N"}), (V{0, 1}));
    EXPECT_EQ(busName({"0", "1"}), "");
    EXPECT_EQ(busName({"A", "A"}), "");
}

TEST(Trigger, EdgesAndLevels)
{
    using L = Level;
    using K = TriggerKind;
    Trigger t;
    EXPECT_FALSE(t.feed({L::High})); // no conditions
    t.arm({{0, K::Rising}});
    EXPECT_FALSE(t.feed({L::High})); // first value is no edge
    EXPECT_FALSE(t.feed({L::Low}));
    EXPECT_TRUE(t.feed({L::High}));
    EXPECT_FALSE(t.feed({L::High}));
    EXPECT_FALSE(t.feed({L::Pull1})); // still high
    t.feed({L::Z});
    EXPECT_TRUE(t.feed({L::High}));
    t.feed({L::Low});
    t.gap();
    EXPECT_FALSE(t.feed({L::High}));
    t.arm({{0, K::Edge}});
    t.feed({L::High});
    EXPECT_TRUE(t.feed({L::Low}));

    t.arm({{0, K::High}, {1, K::Low}}); // pattern, also right at the start
    EXPECT_TRUE(t.feed({L::High, L::Weak0}));
    EXPECT_FALSE(t.feed({L::High, L::Gap}));
    EXPECT_FALSE(t.feed({L::High, L::Z}));

    t.arm({{0, K::Falling}, {1, K::Rising}, {2, K::High}}); // any edge, all levels
    t.feed({L::High, L::Low, L::Low});
    EXPECT_FALSE(t.feed({L::Low, L::Low, L::Low}));
    EXPECT_FALSE(t.feed({L::Low, L::Low, L::High}));
    EXPECT_TRUE(t.feed({L::Low, L::High, L::High}));
}

TEST(Capture, WritesVcd)
{
    Capture c;
    const int a = c.addTrack("dev0", "D(1)"), b = c.addTrack("dev1", "Y");
    c.set(a, 10.0, Level::High);
    c.set(b, 10.0, Level::Z);
    c.set(a, 10.0005, Level::Pull0);
    c.extend(10.001);
    std::ostringstream s;
    c.writeVcd(s);
    EXPECT_EQ(s.str(), "$timescale 1us $end\n$scope module dev0 $end\n$var wire 1 ! D[1] $end\n$upscope $end\n"
                       "$scope module dev1 $end\n$var wire 1 \" Y $end\n$upscope $end\n$enddefinitions $end\n"
                       "$dumpvars\nx!\nx\"\n$end\n#0\n1!\nz\"\n#500\n0!\n#1000\n");
}

TEST(DemoBoard, TellsItsStory)
{
    DemoBoard board;
    Chain chain(board);
    chain.detect();
    ASSERT_EQ(chain.devices().size(), 2u);
    for (size_t i = 0; i < 2; ++i) {
        EXPECT_TRUE(board.bsdl()[i]->warnings.empty());
        ASSERT_TRUE(board.bsdl()[i]->matchesIdcode(*chain.devices()[i].idcode));
        chain.assign(i, board.bsdl()[i]);
    }
    const auto state = [&](double t, size_t dev, const std::string &port) {
        board.setTime(t);
        Sample s = chain.sample();
        if (s.status == SampleStatus::Rearmed)
            s = chain.sample();
        EXPECT_EQ(s.status, SampleStatus::Ok) << s.message;
        for (const auto &p : buildPinMap(*board.bsdl()[dev]))
            if (p.port == port && s.status == SampleStatus::Ok)
                return decodePin(*board.bsdl()[dev], p, s.boundary[dev]);
        return PinState{};
    };
    EXPECT_EQ(state(1.0, 0, "P3V3_EN").output, Drive::High);
    EXPECT_EQ(state(1.0, 0, "P3V3_OK").input, false);
    EXPECT_EQ(state(1.2, 0, "P3V3_OK").input, true);
    EXPECT_EQ(state(3.0, 1, "BOOT_DONE").output, Drive::Z);
    EXPECT_EQ(state(8.0, 1, "BOOT_DONE").output, Drive::High);
    board.setTime(DemoBoard::Period - 1);
    EXPECT_EQ(chain.sample().status, SampleStatus::Lost);
    EXPECT_EQ(state(DemoBoard::Period + 1.0, 0, "P3V3_EN").output, Drive::High);
}
