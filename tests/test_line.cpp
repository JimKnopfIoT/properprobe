// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "chain.h"
#include "line.h"
#include "simchain.h"

#include <gtest/gtest.h>

#include <cmath>
#include <random>

using namespace properprobe;

// Samples a level that is given as a function of time.
template <typename F> static void watch(LineAnalyzer &a, double rate, int windows, F level)
{
    const size_t n = size_t(rate * 0.016);
    for (int w = 0; w < windows; ++w) {
        Bits b;
        for (size_t i = 0; i < n; ++i)
            b.push_back(level(w * 0.0231 + double(i) / rate));
        a.add(b, 1 / rate);
    }
}

static auto uart(const std::string &text, double baud, double pause)
{
    return [=](double t) -> uint8_t {
        const double frame = 10 / baud + pause;
        const auto n = size_t(t / frame);
        const int bit = int((t - double(n) * frame) * baud);
        const auto c = uint8_t(text[n % text.size()]);
        return bit == 0 ? 0 : bit <= 8 ? (c >> (bit - 1)) & 1 : 1;
    };
}

TEST(Line, FindsUartAndItsRate)
{
    const std::string text = "Temp 350 C\r\n";
    for (double baud : {1200, 2400, 9600})
        for (double pause : {0.0, 0.0007, 0.0093})
            for (double error : {0.985, 1.0, 1.015}) {
                LineAnalyzer a;
                watch(a, 38000, 40, uart(text, baud * error, pause));
                const LineReport r = a.report();
                EXPECT_EQ(r.kind, LineReport::Uart) << baud << " " << pause << " " << error;
                EXPECT_EQ(r.baud, int(baud));
                // At 1200 Bd a window is too short for a pause and a whole frame.
                if (baud > 1200) {
                    EXPECT_GE(r.bytes.size(), 10u) << baud << " " << pause << " " << error;
                }
                size_t known = 0;
                for (uint8_t b : r.bytes)
                    known += text.find(char(b)) != std::string::npos;
                EXPECT_GE(known * 100, r.bytes.size() * 95) << baud << " " << pause << " " << error;
            }
}

TEST(Line, DoesNotInventData)
{
    LineAnalyzer a;
    watch(a, 8000, 20, [](double) -> uint8_t { return 1; });
    EXPECT_EQ(a.report().kind, LineReport::Quiet);
    EXPECT_TRUE(a.report().level);

    a.clear();
    watch(a, 8000, 40, [](double t) -> uint8_t { return std::fmod(t, 0.002) < 0.0005; });
    EXPECT_EQ(a.report().kind, LineReport::Clock);
    EXPECT_NEAR(a.report().frequency, 500, 10);
    EXPECT_NEAR(a.report().duty, .25, .03);

    // As measured on a soldering station: changing width, every eighth period longer
    a.clear();
    watch(a, 7813, 60, [](double t) -> uint8_t {
        const double n = std::fmod(t, 0.0417);
        const int k = std::min(7, int(n / 0.0051));
        return n - k * 0.0051 < 0.0012 + 0.0002 * k;
    });
    EXPECT_EQ(a.report().kind, LineReport::Clock);
    EXPECT_NEAR(a.report().frequency, 196, 5);

    // The same station with more samples: pulses of 10 us between the others
    a.clear();
    watch(a, 104488, 60, [](double t) -> uint8_t {
        const double p = std::fmod(t, 0.00519);
        return p < 0.00141 || (p > 0.0027 && p < 0.00271 && std::fmod(t, 0.0156) < 0.00519);
    });
    EXPECT_EQ(a.report().kind, LineReport::Clock);
    EXPECT_NEAR(a.report().frequency, 192.7, 2);
    EXPECT_NEAR(a.report().duty, .272, .01);
    EXPECT_LT(a.report().shortest, 20e-6);

    // A pulse of one sample every 10 ms
    a.clear();
    watch(a, 4651, 60, [](double t) -> uint8_t { return std::fmod(t, 0.01) > 0.00022; });
    EXPECT_EQ(a.report().kind, LineReport::Clock);
    EXPECT_NEAR(a.report().frequency, 100, 3);

    // Much faster than the samples: SPI clock, UART with 115200 Bd, noise
    a.clear();
    watch(a, 8000, 40, [](double t) -> uint8_t { return std::fmod(t * 1.1e6, 1) < .5; });
    EXPECT_EQ(a.report().kind, LineReport::TooFast);
    a.clear();
    watch(a, 8000, 40, uart("Temp 350 C\r\n", 115200, 0));
    EXPECT_EQ(a.report().kind, LineReport::TooFast);
    std::mt19937 rng(1);
    for (double rate : {8000., 38000.})
        for (int hold : {3, 7, 20}) {
            a.clear();
            uint8_t level = 1;
            for (int w = 0; w < 40; ++w) {
                Bits b;
                while (b.size() < size_t(rate * .016)) {
                    b.insert(b.end(), size_t(hold) + rng() % size_t(hold * 3), level);
                    level = !level;
                }
                a.add(b, 1 / rate);
            }
            EXPECT_NE(a.report().kind, LineReport::Uart) << rate << " " << hold;
        }
}

// Measured distances of the samples differ a little from window to window.
TEST(Line, KeepsWindowsWithSlightlyDifferentSteps)
{
    LineAnalyzer a;
    for (int w = 0; w < 30; ++w) {
        Bits b;
        for (int i = 0; i < 300; ++i)
            b.push_back(i % 60 < 15);
        a.add(b, 1e-4 * (1 + 0.002 * (w % 5 - 2)));
    }
    EXPECT_EQ(a.windows().size(), 30u);
    EXPECT_NEAR(a.report().step, 1e-4, 2e-7);
    EXPECT_EQ(a.report().kind, LineReport::Clock);
    a.add(Bits(10, 0), 2e-4); // another speed
    EXPECT_EQ(a.windows().size(), 1u);
}

TEST(Line, FindsI2c)
{
    // Reads two bytes from an EEPROM, with a repeated start.
    Bits scl, sda;
    const auto put = [&](int c, int d, int n = 2) {
        scl.insert(scl.end(), size_t(n), uint8_t(c));
        sda.insert(sda.end(), size_t(n), uint8_t(d));
    };
    const auto byte = [&](int v, bool ack) {
        for (int i = 8; i >= 0; --i) {
            const int d = i ? (v >> (i - 1)) & 1 : !ack;
            put(0, d);
            put(1, d);
        }
    };
    for (int k = 0; k < 4; ++k) {
        put(1, 1, 9);
        put(1, 0);
        byte(0xa0, true);
        byte(0x10 + k, true);
        put(0, 1);
        put(1, 1);
        put(1, 0);
        byte(0xa1, true);
        byte(0x5a, true);
        byte(0xc3, false);
        put(0, 0);
        put(1, 0);
        put(1, 1);
    }
    I2cFinder a, swapped;
    a.add(scl, sda);
    swapped.add(sda, scl);
    ASSERT_TRUE(a.found());
    EXPECT_FALSE(swapped.found());
    ASSERT_EQ(a.messages().size(), 8u);
    EXPECT_FALSE(a.messages()[2].restart);
    EXPECT_TRUE(a.messages()[3].restart);
    EXPECT_GT(a.messages()[3].start, a.messages()[2].start);
    EXPECT_EQ(a.messages()[2].bytes, (std::vector<uint8_t>{0xa0, 0x11}));
    EXPECT_EQ(a.messages()[3].bytes, (std::vector<uint8_t>{0xa1, 0x5a, 0xc3}));
    EXPECT_EQ(a.messages()[3].acks, (std::vector<bool>{true, true, false}));

    std::mt19937 rng(5);
    I2cFinder noise;
    for (int w = 0; w < 200; ++w) {
        Bits x, y;
        for (int i = 0; i < 4000; ++i) {
            x.push_back(i && rng() % 3 ? x.back() : rng() & 1);
            y.push_back(i && rng() % 5 ? y.back() : rng() & 1);
        }
        noise.add(x, y);
        ASSERT_FALSE(noise.found());
    }
}

TEST(Line, KnowsBusPins)
{
    EXPECT_EQ(pinFunction("STM32F103RB", "PA9"), "USART1_TX");
    EXPECT_EQ(pinFunction("STM32F103RB", "PC8"), "");
    EXPECT_EQ(pinFunction("XC7A35T", "PA9"), "");
}

TEST(Line, BurstReadsOneCell)
{
    const auto alpha = std::make_shared<Bsdl>(loadBsdl(TEST_DATA "/alpha.bsd"));
    SimChain sim;
    sim.add(alpha);
    sim.add(alpha).boundary = {1, 0, 1, 1, 0, 0, 1, 0, 1, 1};
    Chain chain(sim);
    chain.detect();
    chain.assign(1, alpha);
    const Bits expected{1, 0, 1, 1, 0, 0, 1, 0, 1, 1};
    for (int cell = 0; cell < 10; ++cell) {
        const Burst b = chain.burst(1, cell, 1000);
        EXPECT_EQ(b.clocksPerSample, cell + 2 + 5);
        EXPECT_EQ(b.levels.size(), 1000u / size_t(cell + 7));
        EXPECT_EQ(b.levels, Bits(b.levels.size(), expected[size_t(cell)]));
    }
    EXPECT_EQ(chain.sample().status, SampleStatus::Ok); // goes on as before
    EXPECT_FALSE(sim.extestSeen());
    EXPECT_THROW(chain.burst(0, 0, 1000), ChainError); // no file
}
