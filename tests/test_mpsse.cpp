// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "chain.h"
#include "mpsse.h"
#include "simchain.h"

#include <gtest/gtest.h>

#include <random>
#include <utility>

using namespace properprobe;

namespace {

// Software model of the MPSSE command processor (FTDI AN_108) on top of any
// Transport.
class FakeMpsse : public ByteIo {
public:
    explicit FakeMpsse(Transport &t) : t_(t) {}

    void write(const Bytes &d) override
    {
        size_t i = 0;
        auto get = [&] { return d.at(i++); };
        while (i < d.size()) {
            const uint8_t cmd = get();
            switch (cmd) {
            case 0x19:
            case 0x39: {
                size_t n = get();
                n += size_t(get()) << 8;
                for (size_t k = 0; k <= n; ++k)
                    bits(Bits(8, tms_), unpack(get(), 8), cmd == 0x39);
                break;
            }
            case 0x1b:
            case 0x3b: {
                const size_t n = get() + 1u;
                ASSERT_LE(n, 8u);
                bits(Bits(n, tms_), unpack(get(), n), cmd == 0x3b);
                break;
            }
            case 0x4b:
            case 0x6b: {
                const size_t n = get() + 1u;
                ASSERT_LE(n, 7u);
                const uint8_t v = get();
                const Bits tms = unpack(v, n);
                bits(tms, Bits(n, v >> 7), cmd == 0x6b);
                tms_ = n == 7 ? v >> 7 : tms.back(); // as a real FT2232H does
                break;
            }
            case 0x80:
                low = get();
                lowDir = get();
                tms_ = (low >> 3) & 1;
                break;
            case 0x82:
                high = get();
                highDir = get();
                break;
            case 0x86:
                divisor = get();
                divisor += get() << 8;
                break;
            case 0x85: case 0x87: case 0x8a: case 0x8d: case 0x97:
                break;
            default:
                rx_.insert(rx_.end(), {0xfa, cmd});
            }
        }
        maxPending = std::max(maxPending, rx_.size());
    }
    Bytes exchange(const Bytes &data, size_t n) override
    {
        ++exchanges;
        return ByteIo::exchange(data, n);
    }
    int exchanges = 0;
    Bytes read(size_t n) override
    {
        if (n > rx_.size())
            throw TransportError("fake: not enough data");
        const Bytes r(rx_.begin(), rx_.begin() + long(n));
        rx_.erase(rx_.begin(), rx_.begin() + long(n));
        return r;
    }
    size_t unread() const { return rx_.size(); }

    uint8_t low = 0, lowDir = 0, high = 0, highDir = 0;
    int divisor = -1;
    size_t maxPending = 0;

private:
    static Bits unpack(uint8_t v, size_t n)
    {
        Bits b(n);
        for (size_t k = 0; k < n; ++k)
            b[k] = (v >> k) & 1;
        return b;
    }
    void bits(const Bits &tms, const Bits &tdi, bool read)
    {
        Bits tdo;
        t_.clock(tms, tdi, &tdo);
        if (!read)
            return;
        uint8_t v = 0; // bits enter at the top and move down
        for (uint8_t b : tdo)
            v = uint8_t((v >> 1) | (b << 7));
        rx_.push_back(v);
    }
    Transport &t_;
    uint8_t tms_ = 1;
    Bytes rx_;
};

// The ChipWhisperer's firmware (naeusb_mpsse.c), as far as it differs.
class FakeHusky : public ByteIo {
public:
    explicit FakeHusky(Transport &t) : t_(t) {}
    void write(const Bytes &d) override
    {
        for (size_t i = 0; i < d.size();) {
            if (locked_) // a packet waits, nothing is processed: the write runs into its time limit
                throw TransportError("fake: blocked");
            const uint8_t cmd = d.at(i++);
            if (cmd == 0x81) {
                rx_ = {0};
                locked_ = true;
            } else if (cmd == 0x87) {
                locked_ = true; // even without data
            } else if (cmd == 0x80 || cmd == 0x82) {
                if (cmd == 0x80)
                    tms_ = (d.at(i) >> 3) & 1;
                i += 2;
            } else if (cmd == 0x86) {
                i += 2;
            } else if (cmd & 0x80) {
                continue; // ignored
            } else if (cmd & 0x02) {
                const size_t n = d.at(i++) + 1u;
                const uint8_t v = d.at(i++);
                uint8_t in = 0;
                for (size_t k = 0; k < n; ++k) {
                    const uint8_t bit = (v >> k) & 1;
                    if (cmd & 0x40) {
                        tms_ = bit;
                        in = uint8_t((in >> 1) | one(v >> 7) << (7 - k)); // its mistake
                    } else {
                        in = uint8_t((in >> 1) | one(bit) << 7);
                    }
                }
                reply(cmd, in);
            } else {
                size_t n = d.at(i++);
                n += (size_t(d.at(i++)) << 8) + 1;
                for (; n; --n) {
                    if (locked_)
                        throw TransportError("fake: blocked");
                    const uint8_t v = d.at(i++);
                    uint8_t in = 0;
                    for (int k = 0; k < 8; ++k)
                        in = uint8_t((in >> 1) | one((v >> k) & 1) << 7);
                    reply(cmd, in);
                }
            }
        }
    }
    Bytes read(size_t n) override
    {
        if (!locked_ || n != rx_.size())
            throw TransportError("fake: no such packet");
        locked_ = false;
        return std::exchange(rx_, {});
    }
    bool idle() const { return !locked_ && rx_.empty(); }

private:
    uint8_t one(int tdi)
    {
        Bits tdo;
        t_.clock({tms_}, {uint8_t(tdi)}, &tdo);
        return tdo[0];
    }
    void reply(uint8_t cmd, uint8_t v)
    {
        if (!(cmd & 0x20))
            return;
        rx_.push_back(v);
        locked_ = rx_.size() == 62;
    }
    Transport &t_;
    uint8_t tms_ = 1;
    bool locked_ = false;
    Bytes rx_;
};

// Records what arrives and answers with a known sequence.
struct Recorder : Transport {
    Bits tms, tdi, tdo;
    std::mt19937 rng{7};
    void clock(const Bits &m, const Bits &d, Bits *o) override
    {
        tms.insert(tms.end(), m.begin(), m.end());
        tdi.insert(tdi.end(), d.begin(), d.end());
        Bits r(m.size());
        for (auto &b : r)
            b = rng() & 1;
        tdo.insert(tdo.end(), r.begin(), r.end());
        if (o)
            *o = r;
    }
};

struct Rig {
    FakeMpsse *fake;
    std::unique_ptr<MpsseTransport> dev;
    explicit Rig(Transport &t, MpsseConfig cfg = {})
    {
        auto io = std::make_unique<FakeMpsse>(t);
        fake = io.get();
        dev = std::make_unique<MpsseTransport>(std::move(io), cfg);
    }
};

} // namespace

TEST(Mpsse, TransfersArbitraryPatterns)
{
    Recorder rec;
    MpsseConfig cfg;
    cfg.maxResponse = 16;
    Rig rig(rec, cfg);
    std::mt19937 rng(3);
    for (int round = 0; round < 600; ++round) {
        const size_t n = rng() % 400;
        const unsigned flip = 1 + rng() % 40; // from chaotic to long runs
        Bits tms(n), tdi(n);
        uint8_t m = rng() & 1;
        for (size_t i = 0; i < n; ++i) {
            if (rng() % flip == 0)
                m ^= 1;
            tms[i] = m;
            tdi[i] = rng() & 1;
        }
        rec.tms.clear();
        rec.tdi.clear();
        rec.tdo.clear();
        const bool read = round % 3 != 0;
        Bits tdo;
        rig.dev->clock(tms, tdi, read ? &tdo : nullptr);
        ASSERT_EQ(rec.tms, tms);
        ASSERT_EQ(rec.tdi, tdi);
        if (read) {
            ASSERT_EQ(tdo, rec.tdo);
        }
        ASSERT_EQ(rig.fake->unread(), 0u);
    }
    EXPECT_LE(rig.fake->maxPending, 16u);
}

TEST(Mpsse, WorksWithAChipWhisperer)
{
    Recorder rec;
    auto io = std::make_unique<FakeHusky>(rec);
    FakeHusky &fake = *io;
    MpsseConfig cfg;
    cfg.imitation = true;
    cfg.maxResponse = 62;
    MpsseTransport dev(std::move(io), cfg);
    EXPECT_DOUBLE_EQ(dev.setFrequency(5e6), 500e3);
    EXPECT_EQ(dev.burstSpeed(), 0);
    std::mt19937 rng(5);
    for (int round = 0; round < 600; ++round) {
        const size_t n = round < 20 ? size_t(488 + round) : rng() % 3000; // around a full packet
        const unsigned flip = round < 20 ? 100000 : 1 + rng() % 60;
        Bits tms(n), tdi(n);
        uint8_t m = 1;
        for (size_t i = 0; i < n; ++i) {
            if (rng() % flip == 0)
                m ^= 1;
            tms[i] = m;
            tdi[i] = rng() & 1;
        }
        rec.tms.clear();
        rec.tdi.clear();
        rec.tdo.clear();
        const bool read = round < 20 || round % 3 != 0;
        Bits tdo;
        dev.clock(tms, tdi, read ? &tdo : nullptr);
        ASSERT_EQ(rec.tms, tms);
        ASSERT_EQ(rec.tdi, tdi);
        if (read) {
            ASSERT_EQ(tdo, rec.tdo);
        }
        ASSERT_TRUE(fake.idle());
    }
}

// Evenly spaced samples need a single transfer, however long it is.
TEST(Mpsse, SendsLongBurstsInOnePiece)
{
    Recorder rec;
    MpsseConfig cfg;
    cfg.maxResponse = 2048;
    cfg.exchange = true;
    Rig rig(rec, cfg);
    Bits tms, tdi, tdo;
    for (int i = 0; i < 100000; ++i) {
        tms.push_back(i % 119 < 4 || i % 119 > 116);
        tdi.push_back(i % 7 == 0);
    }
    rec.tms.clear();
    rec.tdi.clear();
    rec.tdo.clear();
    rig.fake->exchanges = 0;
    rig.dev->clock(tms, tdi, &tdo);
    EXPECT_EQ(rec.tms, tms);
    EXPECT_EQ(rec.tdi, tdi);
    EXPECT_EQ(tdo, rec.tdo);
    EXPECT_EQ(rig.fake->exchanges, 1);
    EXPECT_GT(rig.dev->transferTime(), 0);
}

TEST(Mpsse, SetsPinsAndKeepsTckLow)
{
    Recorder rec;
    MpsseConfig cfg;
    cfg.gpioValue = 0x0a1b; // TCK high on purpose
    cfg.gpioDirection = 0x0f14;
    Rig rig(rec, cfg);
    EXPECT_EQ(rig.fake->low, 0x1a);
    EXPECT_EQ(rig.fake->lowDir, 0x1b); // TDO stays an input
    EXPECT_EQ(rig.fake->high, 0x0a);
    EXPECT_EQ(rig.fake->highDir, 0x0f);
}

TEST(Mpsse, NeverExceedsRequestedFrequency)
{
    Recorder rec;
    MpsseConfig h;
    h.highSpeed = true;
    Rig fast(rec, h), slow(rec);
    EXPECT_DOUBLE_EQ(fast.dev->setFrequency(1e9), 30e6);
    EXPECT_DOUBLE_EQ(fast.dev->setFrequency(10e6), 10e6);
    EXPECT_EQ(fast.fake->divisor, 2);
    EXPECT_DOUBLE_EQ(fast.dev->setFrequency(29e6), 15e6);
    EXPECT_DOUBLE_EQ(slow.dev->setFrequency(1e9), 6e6);
    EXPECT_DOUBLE_EQ(slow.dev->setFrequency(1e6), 1e6);
    EXPECT_THROW(slow.dev->setFrequency(0), TransportError);
}

TEST(Mpsse, RejectsDeviceThatIsNotMpsse)
{
    struct Silent : ByteIo {
        void write(const Bytes &) override {}
        Bytes read(size_t n) override { return Bytes(n, 0); }
    };
    EXPECT_THROW(MpsseTransport(std::make_unique<Silent>(), {}), TransportError);
}

TEST(Mpsse, SamplesSimulatedChain)
{
    const auto alpha = std::make_shared<Bsdl>(loadBsdl(TEST_DATA "/alpha.bsd"));
    const auto beta = std::make_shared<Bsdl>(loadBsdl(TEST_DATA "/beta.bsd"));
    SimChain sim;
    sim.add(alpha).boundary = {1, 0, 1, 1, 0, 0, 1, 0, 1, 1};
    sim.add(beta).boundary = {0, 1};
    Rig rig(sim);
    Chain chain(*rig.dev);
    chain.detect();
    ASSERT_EQ(chain.devices().size(), 2u);
    EXPECT_EQ(chain.totalIrLength(), 14);
    chain.assign(0, alpha);
    chain.assign(1, beta);
    for (int i = 0; i < 3; ++i) {
        const Sample s = chain.sample();
        ASSERT_EQ(s.status, SampleStatus::Ok) << s.message;
        EXPECT_EQ(s.boundary[0], sim.device(0).boundary);
        EXPECT_EQ(s.boundary[1], sim.device(1).boundary);
    }
    EXPECT_FALSE(sim.extestSeen());
}
