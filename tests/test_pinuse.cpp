// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fake_stm32.h"
#include "pinuse.h"

#include <gtest/gtest.h>

namespace {

struct Bench {
    FakeStm32 chip;
    Chain chain{chip};
    Bench()
    {
        chain.detect();
        chain.setIrLength(0, 4);
        chain.setIrLength(1, 5);
        chip.memory = {{0x40021004, 0}, {0x40021018, 0}, {0x4002101c, 0}, {0x40010004, 0}};
        for (uint32_t port = 0; port < 5; ++port)
            for (uint32_t r = 0; r < 4; ++r)
                chip.memory[0x40010800 + port * 0x400 + r * 4] = r < 2 ? 0x44444444 : 0;
    }
    PinUses read()
    {
        ArmDebug d(chain, 0);
        return readPinUses(d);
    }
    void pin(char port, int n, uint32_t config)
    {
        uint32_t &r = chip.memory[0x40010800 + uint32_t(port - 'A') * 0x400 + (n < 8 ? 0 : 4)];
        r = (r & ~(15u << (n % 8 * 4))) | config << (n % 8 * 4);
    }
    uint32_t &apb2() { return chip.memory[0x40021018]; }
    uint32_t &apb1() { return chip.memory[0x4002101c]; }
    uint32_t &remap() { return chip.memory[0x40010004]; }
};

} // namespace

TEST(PinUse, PlainPins)
{
    Bench b;
    EXPECT_EQ(b.read().at("PA0").kind, PinUse::NoClock);
    b.apb2() = 1 << 2; // port A only
    b.pin('A', 1, 0x3); // push-pull
    b.pin('A', 2, 0x6); // open drain
    b.pin('A', 3, 0x8); // pull-down
    b.pin('A', 4, 0x8);
    b.chip.memory[0x4001080c] = 1 << 4; // pull-up
    b.pin('A', 5, 0x0);
    b.pin('A', 9, 0xb); // for a peripheral, but all are off
    const PinUses u = b.read();
    EXPECT_EQ(u.at("PA0").kind, PinUse::Reset);
    EXPECT_EQ(u.at("PA1").kind, PinUse::Output);
    EXPECT_EQ(u.at("PA2").kind, PinUse::OpenDrain);
    EXPECT_EQ(u.at("PA3").kind, PinUse::PullDown);
    EXPECT_EQ(u.at("PA4").kind, PinUse::PullUp);
    EXPECT_EQ(u.at("PA5").kind, PinUse::Off);
    EXPECT_EQ(u.at("PA9").kind, PinUse::Idle);
    EXPECT_EQ(u.at("PB0").kind, PinUse::NoClock);
    EXPECT_EQ(u.at(gpioName("JTMS")).function, "JTMS / SWDIO");
    EXPECT_EQ(b.chip.writesToMemory, 0);
}

TEST(PinUse, Uart)
{
    Bench b;
    b.apb2() = 1 | 1 << 2 | 1 << 3 | 1 << 14;
    b.pin('A', 9, 0xb);
    b.pin('B', 6, 0xb);
    b.chip.memory[0x4001380c] = 0x200c; // on, both directions
    EXPECT_EQ(b.read().at("PA9"), (PinUse{PinUse::Function, "USART1_TX"}));
    EXPECT_EQ(b.read().at("PA10"), (PinUse{PinUse::Function, "USART1_RX"}));
    EXPECT_EQ(b.read().at("PB6").kind, PinUse::Idle);
    b.remap() = 1 << 2; // moved
    EXPECT_EQ(b.read().at("PA9").kind, PinUse::Idle);
    EXPECT_EQ(b.read().at("PB6").function, "USART1_TX");
    EXPECT_EQ(b.read().at("PB7").function, "USART1_RX");
    b.remap() = 0;
    b.chip.memory[0x4001380c] = 0x2008; // only sends
    EXPECT_EQ(b.read().at("PA10").kind, PinUse::Reset);
    b.chip.memory[0x4001380c] = 0x000c; // switched off again
    EXPECT_EQ(b.read().at("PA9").kind, PinUse::Idle);
    b.pin('A', 9, 0x3); // now an ordinary output
    EXPECT_EQ(b.read().at("PA9").kind, PinUse::Output);
}

TEST(PinUse, OtherPeripherals)
{
    Bench b;
    b.apb2() = 1 | 1 << 2 | 1 << 3 | 1 << 9 | 1 << 12;
    b.apb1() = 1 << 1 | 1 << 21 | 1 << 23;
    b.chip.memory[0x40013000] = 0x0344; // SPI1 on, master, NSS left to the program
    b.chip.memory[0x40000420] = 0x1000; // TIM3, only channel 4
    b.chip.memory[0x40005400] = 1;
    b.chip.memory[0x40005c40] = 0;
    b.chip.memory[0x40012408] = 1; // ADC1: channels 3 and 9
    b.chip.memory[0x4001242c] = 1 << 20;
    b.chip.memory[0x40012430] = 0;
    b.chip.memory[0x40012434] = 3 | 9 << 5;
    b.pin('A', 4, 0xb);
    b.pin('A', 5, 0xb);
    b.pin('A', 7, 0xb);
    b.pin('A', 3, 0);
    b.pin('A', 2, 0);
    b.pin('B', 0, 0xb);
    b.pin('B', 1, 0xb);
    b.pin('B', 6, 0xf);
    b.pin('B', 7, 0xf);
    const PinUses u = b.read();
    EXPECT_EQ(u.at("PA4").kind, PinUse::Idle);
    EXPECT_EQ(u.at("PA5").function, "SPI1_SCK");
    EXPECT_EQ(u.at("PA6").function, "SPI1_MISO");
    EXPECT_EQ(u.at("PA7").function, "SPI1_MOSI");
    EXPECT_EQ(u.at("PB0").kind, PinUse::Idle);
    EXPECT_EQ(u.at("PB1").function, "TIM3_CH4");
    EXPECT_EQ(u.at("PB6").function, "I2C1_SCL");
    EXPECT_EQ(u.at("PB7").function, "I2C1_SDA");
    EXPECT_EQ(u.at("PA3").function, "ADC1_IN3");
    EXPECT_EQ(u.at("PA2").kind, PinUse::Analog);
    EXPECT_EQ(u.at("PA11").function, "USB_DM");
    EXPECT_EQ(u.at("PA12").function, "USB_DP");
}
