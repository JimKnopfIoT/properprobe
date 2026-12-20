// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "simchain.h"
#include "survey.h"

#include <gtest/gtest.h>

#include <cmath>
#include <thread>

using namespace properprobe;

namespace {

// Lets the pins of a simulated chip move while it is being read.
class MovingBoard : public Transport {
public:
    MovingBoard(SimChain &sim, std::function<void(double, Bits &)> pins) : sim_(sim), pins_(std::move(pins)) {}
    void clock(const Bits &tms, const Bits &tdi, Bits *tdo) override
    {
        if (tdo)
            tdo->clear();
        cycles_ = long(tms.size()) + ++calls_ % 5;
        for (size_t i = 0; i < tms.size(); ++i) {
            pins_(time_, sim_.device(1).boundary);
            time_ += 1.1 / hz_; // pauses between the commands
            Bits one;
            sim_.clock({tms[i]}, {tdi[i]}, &one);
            if (tdo)
                tdo->push_back(one[0]);
        }
    }
    double setSpeed(double hz) override { return hz_ = hz; }
    double burstSpeed() const override { return 1e6; }
    // A real adapter takes a slightly different time for every transfer.
    double transferTime() const override { return cycles_ / hz_ * 1.1 + 0.0003 + 0.00001 * (cycles_ % 7); }
    double hz_ = 4e6;

private:
    SimChain &sim_;
    std::function<void(double, Bits &)> pins_;
    double time_ = 0;
    long cycles_ = 0, calls_ = 0;
};

} // namespace

TEST(Survey, NamesWhatThePinsCarry)
{
    const auto alpha = std::make_shared<Bsdl>(loadBsdl(TEST_DATA "/alpha.bsd"));
    SimChain sim;
    sim.add(alpha);
    sim.add(alpha).boundary = Bits(10, 0);
    // One I2C message of 0xA0 0x35 every 4 ms with 10 kHz, as levels per quarter bit
    Bits scl, sda;
    const auto put = [&](const char *c, const char *d) {
        for (; *c; ++c, ++d) {
            scl.push_back(*c == '1');
            sda.push_back(*d == '1');
        }
    };
    put("1111", "1100");
    for (int v : {0xa0 << 1, 0x35 << 1})
        for (int i = 8; i >= 0; --i)
            put("0110", (v >> i) & 1 ? "1111" : "0000");
    put("0111", "0001");
    MovingBoard board(sim, [&](double t, Bits &b) {
        b[0] = std::fmod(t, 0.002) < 0.0005; // 500 Hz
        const double frame = std::fmod(t, 0.0021) * 9600; // UART, text "Hi"
        const int c = int(t / 0.0021) % 2 ? 'i' : 'H', bit = int(frame);
        b[1] = bit == 0 ? 0 : bit <= 8 ? (c >> (bit - 1)) & 1 : 1;
        const size_t q = size_t(std::fmod(t, 0.004) * 40000);
        b[2] = q < scl.size() ? scl[q] : 1;
        b[3] = q < sda.size() ? sda[q] : 1;
        b[5] = 1; // never moves
    });
    Chain chain(board);
    chain.detect();
    chain.assign(1, alpha);

    Survey survey;
    survey.setPins({{1, 0}, {1, 1}, {1, 2}, {1, 3}, {1, 5}}, 4e6);
    using F = Survey::Finding;
    const auto all = [&] {
        const auto &f = survey.findings();
        return f[0].kind && f[1].kind && f[2].kind && f[3].kind;
    };
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (!all() && std::chrono::steady_clock::now() < end) {
        const Sample s = chain.sample();
        ASSERT_EQ(s.status, SampleStatus::Ok);
        survey.feed(s.boundary);
        survey.step(chain);
        ASSERT_EQ(board.hz_, 4e6); // the recording keeps its speed
    }
    const auto &f = survey.findings();
    EXPECT_EQ(f[0].kind, F::Clock);
    EXPECT_NEAR(f[0].frequency, 500, 15);
    EXPECT_EQ(f[1].kind, F::Uart);
    EXPECT_EQ(f[1].baud, 9600);
    EXPECT_EQ(f[2].kind, F::I2cClock);
    EXPECT_EQ(f[3].kind, F::I2cData);
    EXPECT_EQ(f[4].kind, F::None);
    EXPECT_FALSE(sim.extestSeen());
}
