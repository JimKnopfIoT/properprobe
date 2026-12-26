// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pinuse.h"

namespace properprobe {
namespace {

// Peripherals, in the order of the table below
enum Unit { Usart1, Usart2, Usart3, Spi1, Spi2, I2c1, I2c2, Tim1, Tim2, Tim3, Tim4, Can, Units };

enum Way { Out, In, Both }; // Out: the pin has to be handed over to the peripheral

struct Signal {
    const char *port, *name;
    Unit unit;
    uint32_t needs; // these bits of what readPinUses() finds out about the unit
    Way way;
    int shift, bits;  // field in AFIO_MAPR that moves the signal
    uint32_t choices; // bit n: value n of the field leads to this pin
};

constexpr uint32_t Tx = 8, Rx = 4;             // USART_CR1
constexpr uint32_t Spi = 1 << 6, Nss = 1 << 31; // SPI_CR1; Nss: not left to the program
constexpr uint32_t On = 1;
constexpr uint32_t C1 = 1, C1n = 4, C2 = 1 << 4, C2n = 1 << 6, C3 = 1 << 8, C3n = 1 << 10, C4 = 1 << 12; // TIM_CCER

// From the alternate function tables of the STM32F10x reference manual
constexpr Signal table[]{
    {"PA9", "USART1_TX", Usart1, Tx, Out, 2, 1, 1}, {"PA10", "USART1_RX", Usart1, Rx, In, 2, 1, 1},
    {"PB6", "USART1_TX", Usart1, Tx, Out, 2, 1, 2}, {"PB7", "USART1_RX", Usart1, Rx, In, 2, 1, 2},
    {"PA2", "USART2_TX", Usart2, Tx, Out, 3, 1, 1}, {"PA3", "USART2_RX", Usart2, Rx, In, 3, 1, 1},
    {"PD5", "USART2_TX", Usart2, Tx, Out, 3, 1, 2}, {"PD6", "USART2_RX", Usart2, Rx, In, 3, 1, 2},
    {"PB10", "USART3_TX", Usart3, Tx, Out, 4, 2, 1}, {"PB11", "USART3_RX", Usart3, Rx, In, 4, 2, 1},
    {"PC10", "USART3_TX", Usart3, Tx, Out, 4, 2, 2}, {"PC11", "USART3_RX", Usart3, Rx, In, 4, 2, 2},
    {"PD8", "USART3_TX", Usart3, Tx, Out, 4, 2, 8}, {"PD9", "USART3_RX", Usart3, Rx, In, 4, 2, 8},
    {"PA4", "SPI1_NSS", Spi1, Spi | Nss, Both, 0, 1, 1}, {"PA5", "SPI1_SCK", Spi1, Spi, Both, 0, 1, 1},
    {"PA6", "SPI1_MISO", Spi1, Spi, Both, 0, 1, 1}, {"PA7", "SPI1_MOSI", Spi1, Spi, Both, 0, 1, 1},
    {"PA15", "SPI1_NSS", Spi1, Spi | Nss, Both, 0, 1, 2}, {"PB3", "SPI1_SCK", Spi1, Spi, Both, 0, 1, 2},
    {"PB4", "SPI1_MISO", Spi1, Spi, Both, 0, 1, 2}, {"PB5", "SPI1_MOSI", Spi1, Spi, Both, 0, 1, 2},
    {"PB12", "SPI2_NSS", Spi2, Spi | Nss, Both, 0, 0, 1}, {"PB13", "SPI2_SCK", Spi2, Spi, Both, 0, 0, 1},
    {"PB14", "SPI2_MISO", Spi2, Spi, Both, 0, 0, 1}, {"PB15", "SPI2_MOSI", Spi2, Spi, Both, 0, 0, 1},
    {"PB6", "I2C1_SCL", I2c1, On, Out, 1, 1, 1}, {"PB7", "I2C1_SDA", I2c1, On, Out, 1, 1, 1},
    {"PB8", "I2C1_SCL", I2c1, On, Out, 1, 1, 2}, {"PB9", "I2C1_SDA", I2c1, On, Out, 1, 1, 2},
    {"PB10", "I2C2_SCL", I2c2, On, Out, 0, 0, 1}, {"PB11", "I2C2_SDA", I2c2, On, Out, 0, 0, 1},
    {"PA8", "TIM1_CH1", Tim1, C1, Both, 6, 2, 3}, {"PA9", "TIM1_CH2", Tim1, C2, Both, 6, 2, 3},
    {"PA10", "TIM1_CH3", Tim1, C3, Both, 6, 2, 3}, {"PA11", "TIM1_CH4", Tim1, C4, Both, 6, 2, 3},
    {"PB13", "TIM1_CH1N", Tim1, C1n, Out, 6, 2, 1}, {"PB14", "TIM1_CH2N", Tim1, C2n, Out, 6, 2, 1},
    {"PB15", "TIM1_CH3N", Tim1, C3n, Out, 6, 2, 1}, {"PA7", "TIM1_CH1N", Tim1, C1n, Out, 6, 2, 2},
    {"PB0", "TIM1_CH2N", Tim1, C2n, Out, 6, 2, 2}, {"PB1", "TIM1_CH3N", Tim1, C3n, Out, 6, 2, 2},
    {"PE9", "TIM1_CH1", Tim1, C1, Both, 6, 2, 8}, {"PE11", "TIM1_CH2", Tim1, C2, Both, 6, 2, 8},
    {"PE13", "TIM1_CH3", Tim1, C3, Both, 6, 2, 8}, {"PE14", "TIM1_CH4", Tim1, C4, Both, 6, 2, 8},
    {"PE8", "TIM1_CH1N", Tim1, C1n, Out, 6, 2, 8}, {"PE10", "TIM1_CH2N", Tim1, C2n, Out, 6, 2, 8},
    {"PE12", "TIM1_CH3N", Tim1, C3n, Out, 6, 2, 8},
    {"PA0", "TIM2_CH1", Tim2, C1, Both, 8, 2, 5}, {"PA1", "TIM2_CH2", Tim2, C2, Both, 8, 2, 5},
    {"PA2", "TIM2_CH3", Tim2, C3, Both, 8, 2, 3}, {"PA3", "TIM2_CH4", Tim2, C4, Both, 8, 2, 3},
    {"PA15", "TIM2_CH1", Tim2, C1, Both, 8, 2, 10}, {"PB3", "TIM2_CH2", Tim2, C2, Both, 8, 2, 10},
    {"PB10", "TIM2_CH3", Tim2, C3, Both, 8, 2, 12}, {"PB11", "TIM2_CH4", Tim2, C4, Both, 8, 2, 12},
    {"PA6", "TIM3_CH1", Tim3, C1, Both, 10, 2, 1}, {"PA7", "TIM3_CH2", Tim3, C2, Both, 10, 2, 1},
    {"PB4", "TIM3_CH1", Tim3, C1, Both, 10, 2, 4}, {"PB5", "TIM3_CH2", Tim3, C2, Both, 10, 2, 4},
    {"PB0", "TIM3_CH3", Tim3, C3, Both, 10, 2, 5}, {"PB1", "TIM3_CH4", Tim3, C4, Both, 10, 2, 5},
    {"PC6", "TIM3_CH1", Tim3, C1, Both, 10, 2, 8}, {"PC7", "TIM3_CH2", Tim3, C2, Both, 10, 2, 8},
    {"PC8", "TIM3_CH3", Tim3, C3, Both, 10, 2, 8}, {"PC9", "TIM3_CH4", Tim3, C4, Both, 10, 2, 8},
    {"PB6", "TIM4_CH1", Tim4, C1, Both, 12, 1, 1}, {"PB7", "TIM4_CH2", Tim4, C2, Both, 12, 1, 1},
    {"PB8", "TIM4_CH3", Tim4, C3, Both, 12, 1, 1}, {"PB9", "TIM4_CH4", Tim4, C4, Both, 12, 1, 1},
    {"PD12", "TIM4_CH1", Tim4, C1, Both, 12, 1, 2}, {"PD13", "TIM4_CH2", Tim4, C2, Both, 12, 1, 2},
    {"PD14", "TIM4_CH3", Tim4, C3, Both, 12, 1, 2}, {"PD15", "TIM4_CH4", Tim4, C4, Both, 12, 1, 2},
    {"PA11", "CAN_RX", Can, On, In, 13, 2, 1}, {"PA12", "CAN_TX", Can, On, Out, 13, 2, 1},
    {"PB8", "CAN_RX", Can, On, In, 13, 2, 4}, {"PB9", "CAN_TX", Can, On, Out, 13, 2, 4},
    {"PD0", "CAN_RX", Can, On, In, 13, 2, 8}, {"PD1", "CAN_TX", Can, On, Out, 13, 2, 8},
};

} // namespace

std::string gpioName(const std::string &port)
{
    static const std::map<std::string, std::string> jtag{
        {"JTMS", "PA13"}, {"JTCK", "PA14"}, {"JTDI", "PA15"}, {"JTDO", "PB3"}, {"JTRST", "PB4"}, {"NJTRST", "PB4"}};
    const auto it = jtag.find(port);
    return it == jtag.end() ? port : it->second;
}

PinUses readPinUses(ArmDebug &d)
{
    const uint32_t clocks = d.read(0x40021004);
    const auto enabled = d.read(0x40021018, 2);
    const uint32_t apb2 = enabled[0], apb1 = enabled[1];
    const auto on = [](uint32_t reg, int bit) { return ((reg >> bit) & 1) != 0; };

    uint32_t unit[Units] = {};
    const auto usart = [&](Unit u, uint32_t base) {
        if (const uint32_t v = d.read(base + 0xc); on(v, 13))
            unit[u] = v & (Tx | Rx);
    };
    const auto spi = [&](Unit u, uint32_t base) {
        const uint32_t v = d.read(base);
        unit[u] = (v & Spi) | (on(v, 9) ? 0 : Nss);
    };
    if (on(apb2, 14)) usart(Usart1, 0x40013800);
    if (on(apb1, 17)) usart(Usart2, 0x40004400);
    if (on(apb1, 18)) usart(Usart3, 0x40004800);
    if (on(apb2, 12)) spi(Spi1, 0x40013000);
    if (on(apb1, 14)) spi(Spi2, 0x40003800);
    if (on(apb1, 21)) unit[I2c1] = d.read(0x40005400) & 1;
    if (on(apb1, 22)) unit[I2c2] = d.read(0x40005800) & 1;
    if (on(apb2, 11)) unit[Tim1] = d.read(0x40012c20);
    if (on(apb1, 0)) unit[Tim2] = d.read(0x40000020);
    if (on(apb1, 1)) unit[Tim3] = d.read(0x40000420);
    if (on(apb1, 2)) unit[Tim4] = d.read(0x40000820);
    unit[Can] = on(apb1, 25);
    const bool usb = on(apb1, 23) && !(d.read(0x40005c40) & 3); // neither reset nor powered down
    const uint32_t remap = on(apb2, 0) ? d.read(0x40010004) : 0;

    std::map<int, std::string> converted; // analog channels
    bool converter = false;
    for (int n = 1; n <= 2; ++n) {
        const uint32_t base = n == 1 ? 0x40012400 : 0x40012800;
        if (!on(apb2, 8 + n) || !on(d.read(base + 8), 0))
            continue;
        converter = true;
        const auto s = d.read(base + 0x2c, 3); // SQR1 to 3, the first six are in the last one
        const int count = int(s[0] >> 20 & 15) + 1;
        for (int i = 0; i < count; ++i) {
            std::string &c = converted[int(s[size_t(2 - i / 6)] >> (i % 6 * 5) & 31)];
            const std::string name = "ADC" + std::to_string(n);
            if (c.find(name) == std::string::npos)
                c += (c.empty() ? "" : " / ") + name;
        }
    }

    PinUses out;
    for (int port = 0; port < 5; ++port) {
        const std::string letter = std::string("P") + char('A' + port);
        std::vector<uint32_t> r;
        if (on(apb2, 2 + port))
            r = d.read(0x40010800 + uint32_t(port) * 0x400, 4); // CRL, CRH, IDR, ODR
        for (int n = 0; n < 16; ++n) {
            const std::string name = letter + std::to_string(n);
            PinUse &u = out[name];
            const auto add = [&](const std::string &f) {
                u.kind = PinUse::Function;
                u.function += (u.function.empty() ? "" : " / ") + f;
            };
            if (usb && port == 0 && (n == 11 || n == 12)) { // whatever the port is set to
                add(n == 11 ? "USB_DM" : "USB_DP");
                continue;
            }
            if (r.empty())
                continue;
            const uint32_t v = r[size_t(n / 8)] >> (n % 8 * 4) & 15, mode = v & 3, type = v >> 2;
            const bool output = mode != 0, handedOver = output && type >= 2;
            if (!output && type == 0) {
                const int channel = port == 0 && n < 8 ? n : port == 1 && n < 2 ? 8 + n : port == 2 && n < 6 ? 10 + n : -1;
                u.kind = converter && channel >= 0 ? PinUse::Analog : PinUse::Off;
                if (const auto c = converted.find(channel); c != converted.end())
                    add(c->second + "_IN" + std::to_string(channel));
                continue;
            }
            u.kind = handedOver ? PinUse::Idle : output ? (type == 1 ? PinUse::OpenDrain : PinUse::Output)
                   : type == 1  ? PinUse::Reset : on(r[3], n) ? PinUse::PullUp : PinUse::PullDown;
            if (output && !handedOver)
                continue;
            for (const Signal &s : table)
                if (name == s.port && (unit[s.unit] & s.needs) == s.needs && (s.way == Both || (s.way == Out) == handedOver)
                    && (s.choices >> (remap >> s.shift & ((1u << s.bits) - 1)) & 1))
                    add(s.name);
            if (name == "PA8" && handedOver && (clocks >> 24 & 7) >= 4)
                add("MCO");
        }
    }
    // They are in use right now, and the register that could say otherwise
    // cannot be read.
    out["PA13"] = {PinUse::Function, "JTMS / SWDIO"};
    out["PA14"] = {PinUse::Function, "JTCK / SWCLK"};
    out["PA15"] = {PinUse::Function, "JTDI"};
    out["PB3"] = {PinUse::Function, "JTDO"};
    return out;
}

} // namespace properprobe
