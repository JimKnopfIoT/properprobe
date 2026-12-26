// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "firmware.h"

#include <gtest/gtest.h>

#include <map>

using namespace properprobe;
using Kind = FirmwareError::Kind;

namespace {

std::string jtagulatorFile(const std::string &version)
{
    std::string b(32768, '\0');
    for (size_t i = 0; i < 20000; ++i)
        b[i + 100] = char(i * 7);
    b.replace(16, 40, "JTAGulator FW " + version + "\r\nby somebody" + std::string(40, '\0'), 0, 40);
    uint8_t sum = 0;
    for (const char c : b)
        sum = uint8_t(sum + uint8_t(c));
    b[32767] = char(-sum);
    return b;
}

std::string huskyFile(char product = '\xe5')
{
    std::string b(5000, '\0'); // not a whole number of pages
    for (size_t i = 8; i < b.size(); ++i)
        b[i] = char(i * 13);
    b.replace(0, 8, std::string("\xd0\x30\x08\x20\x01\x02\x08\x00", 8));
    b.replace(1000, 12, "Nov 18 2026", 12);
    b.replace(1100, 20, "ChipWhisperer Husky", 20);
    b.replace(1200, 23, "NewAE Technology Inc.\0", 23);
    b.replace(1300, 4, {'\x3e', '\x2b', product, '\xac'});
    return b;
}

Kind kindOf(const std::function<void()> &f)
{
    try {
        f();
    } catch (const FirmwareError &e) {
        return e.kind;
    }
    ADD_FAILURE() << "no error";
    return Kind::NoDevice;
}

// The boot loader of a Propeller 1, and the program it starts.
class SimPropeller : public SerialLine {
public:
    std::string eeprom = jtagulatorFile("1.11"), ram;
    std::string runsAs; // what the firmware says instead of its version
    bool corrupt = false, present = true, verifyFails = false;
    int written = 0;

    void restart(int) override { state_ = Boot; in_.clear(); out_.clear(); ram = eeprom; }
    void write(const std::string &s) override
    {
        for (const char c : s)
            take(c);
    }
    std::string read(int) override { return std::exchange(out_, {}); }

private:
    enum { Boot, Command, Acks, Running } state_ = Running;
    void take(char c)
    {
        if (state_ == Boot) {
            in_ += c;
            if (in_.size() == 1 && c != '\xf9') { // not for the boot loader: the EEPROM starts
                state_ = Running;
                in_.clear();
                take(c);
            } else if (in_.size() == 509) {
                std::vector<int> bits;
                for (uint8_t s = 'P'; bits.size() < 500;) {
                    bits.push_back(s & 1);
                    s = uint8_t((s << 1) | (((s >> 7) ^ (s >> 5) ^ (s >> 4) ^ (s >> 1)) & 1));
                }
                bool good = present;
                for (size_t i = 0; i < 250; ++i)
                    good = good && (in_[i + 1] & 1) == bits[i];
                for (size_t i = 250; good && i < 500; ++i)
                    out_ += char(0xfe | bits[i]);
                if (good)
                    out_ += "\xff" + std::string(7, '\xfe');
                in_.clear();
                state_ = Command;
            }
        } else if (state_ == Command) {
            in_ += c;
            if (in_.size() % 11 || in_.size() < 22 || in_.size() < 22 + 11 * size_t(value(1)))
                return;
            EXPECT_EQ(value(1), 8192u);
            command_ = value(0);
            std::string image;
            for (size_t i = 0; i < 8192; ++i)
                for (int k = 0; k < 4; ++k)
                    image += char(value(i + 2) >> (8 * k));
            if (corrupt)
                image[5] ^= 1;
            uint8_t sum = 0;
            for (const char b : image)
                sum = uint8_t(sum + uint8_t(b));
            acks_ = sum ? "\xff" : command_ == 3 ? std::string("\xfe") + (verifyFails ? "\xfe\xff" : "\xfe\xfe") : "\xfe";
            ram = image;
            if (!sum && command_ == 3)
                eeprom = image, ++written;
            in_.clear();
            state_ = Acks;
        } else if (state_ == Acks) {
            out_ += acks_[0];
            acks_.erase(0, 1);
            if (acks_.empty())
                state_ = Running;
        } else if (c == '\r') {
            const size_t at = ram.find("JTAGulator FW ");
            if (in_ == "I" && at != std::string::npos)
                out_ += (runsAs.empty() ? ram.substr(at, ram.find('\r', at) - at) : runsAs) + "\r\nDesigned by\r\n\r\n> ";
            else
                out_ += "\r\n> ";
            in_.clear();
        } else {
            in_ += c;
        }
    }
    uint32_t value(size_t n) const
    {
        uint32_t v = 0;
        for (size_t i = 0; i < 11; ++i) {
            const uint32_t c = uint8_t(in_[n * 11 + i]);
            v |= ((c & 1) | ((c >> 3) & 1) << 1 | (i < 10 ? ((c >> 6) & 1) << 2 : 0)) << (3 * i);
        }
        return v;
    }
    std::string in_, out_, acks_;
    uint32_t command_ = 0;
};

// SAM-BA in the ROM of an ATSAM3U, with its errors.
class SimSamba : public SerialLine {
public:
    explicit SimSamba(uint32_t chip, uint32_t flash) : base(flash), id_(chip) {}
    const uint32_t base;
    std::map<uint32_t, uint8_t> memory;
    std::string flash = std::string(0x20000, '\x55'); // an old firmware
    bool fromFlash = false, restarted = false, deaf = false;
    int badPage = -1;

    void write(const std::string &s) override
    {
        if (deaf)
            return;
        EXPECT_FALSE(restarted);
        if (block_) {
            EXPECT_TRUE(drained_) << "command and data in the same packet";
            EXPECT_EQ(s.size(), block_);
            for (size_t i = 0; i < s.size(); ++i)
                memory[at_ + uint32_t(i)] = uint8_t(s[i]);
            block_ = 0;
            return;
        }
        ASSERT_EQ(s.back(), '#');
        unsigned a = 0, b = 0;
        drained_ = false;
        if (s == "N#") {
            out_ += "\n\r";
        } else if (std::sscanf(s.c_str(), "w%x,4#", &a) == 1) {
            const uint32_t v = get(a);
            for (int i = 0; i < 4; ++i)
                out_ += char(v >> (8 * i));
        } else if (std::sscanf(s.c_str(), "W%x,%x#", &a, &b) == 2) {
            put(a, b);
        } else if (std::sscanf(s.c_str(), "S%x,%x#", &a, &b) == 2) {
            at_ = a, block_ = b;
        } else if (std::sscanf(s.c_str(), "o%x,4#", &a) == 1) {
            out_ += char(byte(a, false));
        } else if (std::sscanf(s.c_str(), "R%x,%x#", &a, &b) == 2) {
            EXPECT_TRUE(b & (b - 1)) << "cannot send powers of two";
            for (unsigned i = 0; i < b; ++i)
                out_ += char(byte(a + i, false));
        } else if (std::sscanf(s.c_str(), "G%x#", &a) == 1) {
            run(ram(a + 4), ram(a));
        } else {
            FAIL() << s;
        }
    }
    void drain() override { drained_ = true; }
    std::string read(int) override { return std::exchange(out_, {}); }

private:
    uint8_t byte(uint32_t a, bool processor)
    {
        if (a >= base && a < base + flash.size())
            return processor ? uint8_t(flash[a - base]) : 0;
        return memory.count(a) ? memory[a] : 0;
    }
    uint32_t ram(uint32_t a)
    {
        uint32_t v = 0;
        for (uint32_t i = 0; i < 4; ++i)
            v |= uint32_t(byte(a + i, true)) << (8 * i);
        return v;
    }
    uint32_t get(uint32_t a)
    {
        if (a == 0x400e0740)
            return id_;
        if (a == 0x400e0808 || a == 0x400e0a08)
            return busy_-- > 0 ? 0 : 1;
        if (a == 0x400e080c)
            return fromFlash ? 2 : 0;
        return ram(a);
    }
    void put(uint32_t a, uint32_t v)
    {
        if (a == 0x400e1200) {
            EXPECT_EQ(v, 0xa500000du);
            restarted = true;
        } else if (a == 0x400e0804 || a == 0x400e0a04) {
            EXPECT_EQ(v >> 24, 0x5au);
            busy_ = 2;
            const uint32_t page = v >> 8 & 0xffff;
            if (a == 0x400e0a04) {
                EXPECT_EQ(v & 0xff, 5u); // only erased, nothing is written there
            } else if ((v & 0xff) == 5) {
                flash.assign(flash.size(), '\xff');
            } else if ((v & 0xff) == 1) {
                EXPECT_EQ(latch_.size(), 256u);
                for (const auto &[to, b] : latch_) {
                    EXPECT_EQ((to - base) / 256, page);
                    flash[to - base] = char(uint8_t(flash[to - base]) & b);
                }
                if (int(page) == badPage)
                    flash[page * 256 + 9] ^= 4;
                latch_.clear();
            } else if ((v & 0xff) == 0x0b) {
                EXPECT_EQ(page, 1u);
                fromFlash = true;
            } else {
                EXPECT_EQ(v & 0xff, 0x0du);
            }
        } else {
            for (uint32_t i = 0; i < 4; ++i)
                memory[a + i] = uint8_t(v >> (8 * i));
        }
    }
    // Only the instructions the copier consists of.
    void run(uint32_t pc, uint32_t sp)
    {
        EXPECT_GT(sp, 0x20001200u);
        EXPECT_TRUE(pc & 1);
        uint32_t r[8] = {};
        bool zero = false;
        pc &= ~1u;
        for (int n = 0; n < 1000; ++n) {
            const uint32_t op = ram(pc) & 0xffff;
            uint32_t next = pc + 2;
            if (op == 0x4770)
                return;
            const uint32_t reg = op >> 8 & 7;
            if (op >> 11 == 9) {
                r[reg] = ram(((pc + 4) & ~3u) + (op & 0xff) * 4);
            } else if (op >> 11 == 0x19 && (op & 0xff) == 8) {
                r[3] = ram(r[reg]);
                r[reg] += 4;
            } else if (op >> 11 == 0x18 && (op & 0xff) == 8) {
                for (uint32_t i = 0; i < 4; ++i) {
                    if (r[reg] + i >= base && r[reg] + i < base + flash.size())
                        latch_[r[reg] + i] = uint8_t(r[3] >> (8 * i));
                    else
                        memory[r[reg] + i] = uint8_t(r[3] >> (8 * i));
                }
                r[reg] += 4;
            } else if (op >> 11 == 7) {
                r[reg] -= op & 0xff;
                zero = r[reg] == 0;
            } else if (op >> 8 == 0xd1) {
                if (!zero)
                    next = pc + 4 + uint32_t(int32_t(int8_t(op & 0xff)) * 2);
            } else {
                FAIL() << "instruction " << std::hex << op;
            }
            pc = next;
        }
        FAIL() << "does not return";
    }
    const uint32_t id_;
    std::map<uint32_t, uint8_t> latch_;
    std::string out_;
    uint32_t at_ = 0;
    size_t block_ = 0;
    int busy_ = 0;
    bool drained_ = false;
};

} // namespace

TEST(Firmware, RecognisesFiles)
{
    FirmwareFile f = readFirmware(jtagulatorFile("1.12"));
    EXPECT_EQ(f.device, FirmwareDevice::Jtagulator);
    EXPECT_EQ(f.version, "1.12");
    f = readFirmware(huskyFile());
    EXPECT_EQ(f.device, FirmwareDevice::Husky);
    EXPECT_EQ(f.version, "Nov 18 2026");

    std::string b = jtagulatorFile("1.12");
    b[5000] ^= 1;
    EXPECT_EQ(kindOf([&] { readFirmware(b); }), Kind::Damaged);
    b = jtagulatorFile("1.12").substr(0, 30000);
    EXPECT_EQ(kindOf([&] { readFirmware(b); }), Kind::Damaged);
    EXPECT_EQ(kindOf([&] { readFirmware(huskyFile('\xe6')); }), Kind::OtherChipWhisperer); // Husky Plus
    EXPECT_EQ(kindOf([&] { readFirmware(huskyFile() + std::string(0x20000, 'x')); }), Kind::Damaged);
    EXPECT_EQ(kindOf([&] { readFirmware(huskyFile().substr(0, 400)); }), Kind::UnknownFile);
    EXPECT_EQ(kindOf([&] { readFirmware(""); }), Kind::UnknownFile);
}

TEST(Firmware, UpdatesJtagulator)
{
    SimPropeller sim;
    const FirmwareFile f = readFirmware(jtagulatorFile("1.12"));
    std::vector<int> steps;
    updateJtagulator(sim, f, [&](FirmwareStep s, double p) {
        EXPECT_GE(p, 0);
        EXPECT_LE(p, 1);
        if (steps.empty() || steps.back() != int(s))
            steps.push_back(int(s));
    });
    EXPECT_EQ(steps, (std::vector<int>{0, 2, 3, 4}));
    EXPECT_EQ(sim.eeprom, f.bytes);
    EXPECT_EQ(sim.written, 1);
}

TEST(Firmware, TriesJtagulatorInRam)
{
    SimPropeller sim;
    const FirmwareFile f = readFirmware(jtagulatorFile("1.12"));
    const std::string old = sim.eeprom;
    updateJtagulator(sim, f, {}, true);
    EXPECT_EQ(sim.ram, f.bytes);
    EXPECT_EQ(sim.eeprom, old);
}

TEST(Firmware, KeepsJtagulatorOnTrouble)
{
    const FirmwareFile f = readFirmware(jtagulatorFile("1.12"));
    {
        SimPropeller sim;
        sim.present = false;
        EXPECT_EQ(kindOf([&] { updateJtagulator(sim, f); }), Kind::NoBootLoader);
        EXPECT_EQ(sim.written, 0);
    }
    {
        SimPropeller sim;
        sim.corrupt = true;
        EXPECT_EQ(kindOf([&] { updateJtagulator(sim, f); }), Kind::TrialFailed);
        EXPECT_EQ(sim.written, 0);
    }
    {
        SimPropeller sim;
        sim.runsAs = "JTAGulator FW 0.1";
        EXPECT_EQ(kindOf([&] { updateJtagulator(sim, f); }), Kind::TrialFailed);
        EXPECT_EQ(sim.written, 0);
    }
    SimPropeller sim;
    sim.verifyFails = true;
    EXPECT_EQ(kindOf([&] { updateJtagulator(sim, f); }), Kind::Verify);
    EXPECT_EQ(kindOf([&] { updateJtagulator(sim, readFirmware(huskyFile())); }), Kind::UnknownFile);
}

TEST(Firmware, WritesHusky)
{
    const FirmwareFile f = readFirmware(huskyFile());
    for (const auto &[chip, base] : {std::pair{0x28000961u, 0xe0000u}, {0x280a0761u, 0x80000u}}) {
        SimSamba sim(chip, base);
        writeSamba(sim, f);
        EXPECT_EQ(sim.flash.substr(0, f.bytes.size()), f.bytes);
        EXPECT_EQ(sim.flash.find_first_not_of('\xff', f.bytes.size()), std::string::npos);
        EXPECT_TRUE(sim.fromFlash);
        EXPECT_TRUE(sim.restarted);
    }
}

TEST(Firmware, KeepsHuskyInBootLoaderOnTrouble)
{
    const FirmwareFile f = readFirmware(huskyFile());
    SimSamba bad(0x28000961, 0xe0000);
    bad.badPage = 7;
    EXPECT_EQ(kindOf([&] { writeSamba(bad, f); }), Kind::Verify);
    EXPECT_FALSE(bad.fromFlash);
    EXPECT_FALSE(bad.restarted);

    SimSamba other(0x285e0a60, 0x80000); // Arduino Due
    const std::string old = other.flash;
    EXPECT_EQ(kindOf([&] { writeSamba(other, f); }), Kind::WrongChip);
    EXPECT_EQ(other.flash, old);

    SimSamba deaf(0x28000961, 0xe0000);
    deaf.deaf = true;
    EXPECT_EQ(kindOf([&] { writeSamba(deaf, f); }), Kind::NoBootLoader);
    EXPECT_EQ(kindOf([&] { writeSamba(deaf, readFirmware(jtagulatorFile("1.12"))); }), Kind::UnknownFile);
}

namespace {

std::string word32(uint32_t v) { return {char(v), char(v >> 8), char(v >> 16), char(v >> 24)}; }
std::string picoFile(size_t pages, uint32_t family = 0xe48bff56, const std::string &name = "github.com/Aodrulez/blueTag")
{
    std::string out;
    for (size_t i = 0; i < pages; ++i) {
        std::string data(476, '\0');
        for (size_t k = 0; k < 256; ++k)
            data[k] = char(i * 31 + k);
        if (i == 1)
            data.replace(0, 60, (name + std::string(60, '\0')).substr(0, 60));
        if (i == 2)
            data.replace(0, 14, std::string("\0" "2.1.2+uart1\0\0", 14));
        out += word32(0x0a324655) + word32(0x9e5d5157) + word32(0x2000) + word32(uint32_t(0x10000000 + i * 256)) + word32(256)
            + word32(uint32_t(i)) + word32(uint32_t(pages)) + word32(family) + data + word32(0x0ab16f30);
    }
    return out;
}

struct SimPico : PicoFlash {
    std::string flash = std::string(65536, 'x');
    int writes = 0, failAt = -1;
    bool restarted = false, flaw = false;
    void erase(uint32_t at, uint32_t size) override { flash.replace(at - Start, size, std::string(size, '\xff')); }
    void write(uint32_t at, const std::string &data) override
    {
        if (writes++ == failAt)
            throw FirmwareError(Kind::Transfer, "unplugged");
        EXPECT_EQ(flash.substr(at - Start, data.size()), std::string(data.size(), '\xff')); // erased
        flash.replace(at - Start, data.size(), data);
    }
    std::string read(uint32_t at, uint32_t size) override
    {
        std::string s = flash.substr(at - Start, size);
        s[7] = char(s[7] ^ int(flaw));
        return s;
    }
    void restart() override { restarted = true; }
};

} // namespace

TEST(Firmware, ReadsUf2ForThePico)
{
    const auto f = readFirmware(picoFile(40));
    EXPECT_EQ(f.device, FirmwareDevice::Pico);
    EXPECT_EQ(f.version, "2.1.2+uart1");
    EXPECT_EQ(f.bytes.size(), 40u * 256);
    EXPECT_EQ(f.bytes[39 * 256 + 5], char(39 * 31 + 5));
    const auto kind = [](std::string b) {
        try {
            readFirmware(std::move(b));
        } catch (const FirmwareError &e) {
            return e.kind;
        }
        return Kind::NotBack;
    };
    EXPECT_EQ(kind(picoFile(40).substr(0, 39 * 512)), Kind::Damaged);
    EXPECT_EQ(kind(picoFile(40).substr(0, 20000)), Kind::Damaged);
    EXPECT_EQ(kind(picoFile(40, 0xe48bff59)), Kind::UnknownFile); // RP2350
    EXPECT_EQ(kind(picoFile(40, 0xe48bff56, "something else")), Kind::UnknownFile);
}

TEST(Firmware, WritesThePico)
{
    const auto f = readFirmware(picoFile(40)); // two and a half sectors
    SimPico p;
    writePico(p, f);
    EXPECT_EQ(p.flash.substr(0, f.bytes.size()), f.bytes);
    EXPECT_EQ(p.flash[3 * 4096], 'x'); // not touched
    EXPECT_TRUE(p.restarted);

    SimPico broken;
    broken.failAt = 2;
    EXPECT_THROW(writePico(broken, f), FirmwareError);
    EXPECT_EQ(broken.flash.substr(0, 256), std::string(256, '\xff')); // starts the boot loader
    SimPico flaw;
    flaw.flaw = true;
    EXPECT_THROW(writePico(flaw, f), FirmwareError);
    EXPECT_FALSE(flaw.restarted);
}
