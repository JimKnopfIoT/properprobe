// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "demoboard.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace properprobe {
namespace {

struct Pin {
    const char *name;
    char mode; // i, o, b (inout)
};

// Cells per pin: input; output with control; or input, output and control.
std::string makeBsdl(const std::string &name, const std::string &idcode, int ir, const std::vector<Pin> &pins)
{
    std::string ports, map, balls, cells;
    int columns = 1;
    while (size_t(columns * columns) < pins.size() + 1)
        ++columns;
    const auto ball = [&](int i) { return "ABCDEFGHJKLMNPRTUVWY"[(i - 1) / columns] + std::to_string((i - 1) % columns + 1); };
    int n = 0, number = 1;
    const auto cell = [&](const std::string &body) {
        cells += (n ? ",\" &\n\"" : "") + std::to_string(n) + " (BC_1, " + body + ")";
        ++n;
    };
    for (const Pin &p : pins) {
        const std::string s = p.name;
        ports += s + (p.mode == 'i' ? " : in bit; " : p.mode == 'o' ? " : out bit; " : " : inout bit; ");
        balls += s + ":" + ball(number) + ", ";
        map += s + ":" + std::to_string(number++) + ", ";
        if (p.mode != 'o')
            cell(s + ", input, X");
        if (p.mode != 'i') {
            cell(s + ", output3, X, " + std::to_string(n + 1) + ", 0, Z");
            cell("*, control, 0");
        }
    }
    const auto attr = [&](const std::string &a, const std::string &v) {
        return "attribute " + a + " of " + name + " : entity is " + v + ";\n";
    };
    const std::string len(size_t(ir) - 2, '0');
    return "entity " + name + " is\ngeneric (PHYSICAL_PIN_MAP : string := \"QFP\");\nport (" + ports
           + "GND : linkage bit);\nconstant QFP : PIN_MAP_STRING := \"" + map + "GND:" + std::to_string(number)
           + "\";\nconstant BGA : PIN_MAP_STRING := \"" + balls + "GND:" + ball(number) + "\";\n" + attr("INSTRUCTION_LENGTH", std::to_string(ir))
           + attr("INSTRUCTION_OPCODE", "\"EXTEST (" + len + "00), SAMPLE (" + len + "10), IDCODE (" + len
                                            + "01), BYPASS (" + std::string(size_t(ir), '1') + ")\"")
           + attr("INSTRUCTION_CAPTURE", "\"" + len + "01\"") + attr("IDCODE_REGISTER", "\"" + idcode + "\"")
           + attr("BOUNDARY_LENGTH", std::to_string(n)) + attr("BOUNDARY_REGISTER", "\"" + cells + "\"") + "end "
           + name + ";\n";
}

} // namespace

DemoBoard::DemoBoard()
{
    bsdl_.push_back(std::make_shared<Bsdl>(parseBsdl(makeBsdl(
        "DEMO_SEQ", "00010000000000010010000000000001", 10,
        {{"PWR_BTN_N", 'i'}, {"P3V3_EN", 'o'}, {"P3V3_OK", 'i'}, {"P2V5_EN", 'o'}, {"P2V5_OK", 'i'},
         {"P1V8_EN", 'o'}, {"P1V8_OK", 'i'}, {"P1V2_EN", 'o'}, {"P1V2_OK", 'i'}, {"P0V9_CORE_EN", 'o'},
         {"P0V9_CORE_OK", 'i'}, {"CLK_LOCKED", 'i'}, {"SOC_RESET_N", 'o'}, {"FAN_TACH", 'i'},
         {"LED_HEARTBEAT", 'o'}, {"LED_FAULT", 'o'}, {"I2C_SCL", 'b'}, {"I2C_SDA", 'b'}}))));
    bsdl_.push_back(std::make_shared<Bsdl>(parseBsdl(makeBsdl(
        "DEMO_SOC", "00100000000000100010000000000001", 4,
        {{"RESET_N", 'i'}, {"BOOT_DONE", 'o'}, {"SPI_CS_N", 'o'}, {"SPI_CLK", 'o'}, {"SPI_MISO", 'i'},
         {"UART_TX", 'o'}, {"IRQ_N", 'i'}, {"GPIO0", 'b'},
         {"POST0", 'o'}, {"POST1", 'o'}, {"POST2", 'o'}, {"POST3", 'o'},
         {"POST4", 'o'}, {"POST5", 'o'}, {"POST6", 'o'}, {"POST7", 'o'}}))));
    for (const auto &b : bsdl_)
        sim_.add(b);
    setTime(0);
}

void DemoBoard::setTime(double now)
{
    const double t = std::fmod(now, Period);
    const bool power = t < Period - 1.2;
    if (power != power_) {
        power_ = power;
        sim_.setPower(power);
    }
    const auto after = [&](double s) { return t >= s; };
    const auto square = [&](double hz) { return std::fmod(t * hz, 1.0) < 0.5; };
    // Pseudo-random but repeatable bit stream.
    const auto noise = [&](double hz, unsigned seed) {
        unsigned x = unsigned(t * hz) * 2654435761u + seed * 40503u;
        x ^= x >> 15;
        x *= 2246822519u;
        return ((x >> 13) & 1u) != 0;
    };
    struct State {
        const char *name;
        bool in, out, drive;
    };
    const bool reset = after(4.1), boot = after(7.0);
    const bool loading = reset && t > 4.4 && !boot, i2c = t > 2.2 && std::fmod(t, 1.5) < 0.5;
    const bool scl = !i2c || square(23), sda = !i2c || noise(23, 1);
    // Progress code of the boot loader
    static constexpr unsigned Codes[] = {0x01, 0x10, 0x11, 0x2A, 0x2B, 0x3C, 0x40, 0x55, 0x7F, 0x80};
    const unsigned post = boot ? 0xA5 : reset ? Codes[std::min(size_t((t - 4.1) / 0.29), std::size(Codes) - 1)] : 0;
    const auto apply = [&](size_t dev, std::initializer_list<State> states) {
        Bits &b = sim_.device(dev).boundary;
        const Bsdl &d = *bsdl_[dev];
        for (size_t i = 0; i < d.cells.size(); ++i)
            for (const State &s : states) {
                if (d.cells[i].port != s.name)
                    continue;
                if (d.cells[i].function == CellFunction::Input)
                    b[i] = s.in;
                else
                    b[i] = s.out;
                if (d.cells[i].controlCell)
                    b[size_t(*d.cells[i].controlCell)] = s.drive;
            }
    };
    apply(0, {{"PWR_BTN_N", !(t > 0.5 && t < 0.8), false, false},
              {"P3V3_EN", false, after(0.9), true},       {"P3V3_OK", after(1.15), false, false},
              {"P2V5_EN", false, after(1.2), true},       {"P2V5_OK", after(1.45), false, false},
              {"P1V8_EN", false, after(1.5), true},       {"P1V8_OK", after(1.7), false, false},
              {"P1V2_EN", false, after(1.75), true},      {"P1V2_OK", after(2.75), false, false}, // late
              {"P0V9_CORE_EN", false, after(2.8), true},  {"P0V9_CORE_OK", after(3.1), false, false},
              {"CLK_LOCKED", after(3.4) && !(t > 3.5 && t < 3.6), false, false},
              {"SOC_RESET_N", false, reset, true},        {"FAN_TACH", after(1.3) && square(9), false, false},
              {"LED_HEARTBEAT", false, square(boot ? 1 : 4), true},
              {"LED_FAULT", false, t > 2.3 && t < 2.75, true},
              {"I2C_SCL", scl, false, !scl},              {"I2C_SDA", sda, false, !sda}});
    apply(1, {{"RESET_N", reset, false, false},           {"BOOT_DONE", false, boot, reset},
              {"SPI_CS_N", false, !loading, reset},       {"SPI_CLK", false, loading && square(31), reset},
              {"SPI_MISO", loading && noise(31, 2), false, false},
              {"UART_TX", false, !boot || noise(19, 3), reset},
              {"IRQ_N", !(boot && std::fmod(t, 2.0) < 0.15), false, false},
              {"GPIO0", boot ? square(2) : true, square(2), boot},
              {"POST0", false, (post & 0x01) != 0, reset}, {"POST1", false, (post & 0x02) != 0, reset},
              {"POST2", false, (post & 0x04) != 0, reset}, {"POST3", false, (post & 0x08) != 0, reset},
              {"POST4", false, (post & 0x10) != 0, reset}, {"POST5", false, (post & 0x20) != 0, reset},
              {"POST6", false, (post & 0x40) != 0, reset}, {"POST7", false, (post & 0x80) != 0, reset}});
}

} // namespace properprobe
