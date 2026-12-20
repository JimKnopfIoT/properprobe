// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "simchain.h"
#include "trace.h"

#include <gtest/gtest.h>

#include <algorithm>

using namespace properprobe;

TEST(Trace, ReadsTheOperationsFromTms)
{
    const auto alpha = std::make_shared<Bsdl>(loadBsdl(TEST_DATA "/alpha.bsd"));
    auto sim = std::make_unique<SimChain>();
    sim->add(alpha).boundary = {1, 0, 1, 1, 0, 0, 1, 0, 1, 1};
    sim->add(alpha);
    Trace trace;
    double now = 0;
    TracingTransport t(std::move(sim), trace, [&] { return now += 1; });
    Chain chain(t);
    chain.detect();
    chain.assign(0, alpha);
    ASSERT_EQ(chain.sample().status, SampleStatus::Ok);
    const auto e = trace.entries();
    const auto has = [&](auto f) { return std::any_of(e.begin(), e.end(), f); };
    EXPECT_EQ(e.front().kind, TraceEntry::Reset);
    EXPECT_TRUE(has([](const TraceEntry &x) { return x.kind == TraceEntry::Dr && toHex(x.tdo).find("020A10DD") != std::string::npos; }));
    EXPECT_TRUE(has([&](const TraceEntry &x) {
        return x.kind == TraceEntry::Ir && instructionNames(x.tdi, chain.devices()) == std::vector<std::string>{"SAMPLE", "BYPASS"};
    }));

    // Equal scans become one entry with the newest answer.
    const size_t before = e.size();
    for (int i = 0; i < 50; ++i)
        chain.sample();
    const auto after = trace.entries();
    EXPECT_EQ(after.size(), before);
    EXPECT_EQ(after.back().count, 51u);
    EXPECT_GT(after.back().last, after.back().time);
    EXPECT_EQ(after.back().tdo.size(), 32u + 10 + 1);
    const auto recent = trace.recent();
    ASSERT_EQ(recent.size(), Trace::MaxRecent);
    EXPECT_EQ(recent.back().count, 1u);
    EXPECT_GT(recent.back().time, recent[recent.size() - 2].time);
}

TEST(Trace, ForgetsTheOldest)
{
    Trace t;
    for (size_t i = 0; i < Trace::MaxEntries + 10; ++i)
        t.add({TraceEntry::Dr, double(i), 0, 1, bitsFromU32(uint32_t(i)), {}});
    ASSERT_EQ(t.entries().size(), Trace::MaxEntries);
    EXPECT_EQ(t.entries().front().time, 10);
    EXPECT_EQ(toHex({1, 0, 0, 0, 1, 1}), "31");
    EXPECT_TRUE(instructionNames({1, 1}, {}).empty());
}
