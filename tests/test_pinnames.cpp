// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pinnames.h"

#include <gtest/gtest.h>

using namespace properprobe;

static std::string names(const std::string &text, PinFileType type)
{
    std::string s;
    for (const PinName &n : parsePinNames(text, type))
        s += normalPin(n.pin) + "=" + n.signal + " ";
    return s;
}

static const char Qsf[] = R"(# set_location_assignment PIN_1 -to comment
set_global_assignment -name DEVICE EPM240T100C5
set_location_assignment PIN_12 -to clk
set_location_assignment PIN_A7 -to "led[0]"
	set_location_assignment -to led[1] PIN_B7 # comment
set_location_assignment LCCOMB_X1_Y1_N0 -to inner
set_instance_assignment -name IO_STANDARD "3.3-V LVTTL" -to clk
set_location_assignment PIN_P3 \
 -to wrapped
set_location_assignment PIN_5 -to PIN_name
set_location_assignment PIN_6 -to
)";

static const char Ucf[] = R"(# NET "old" LOC = "P1";
NET "clk" LOC = "P12" | IOSTANDARD = LVCMOS33;
net led<0> loc=a7; NET "led<1>" LOC = B7 ;
NET "wide"   # comment ; here
    IOSTANDARD = LVTTL |
    LOC = "P33";
NET "clk" TNM_NET = clk;
INST "x" LOC = "SLICE_X1Y1";
NET "open" LOC = "P9")";

static const char Xdc[] = R"(#set_property PACKAGE_PIN A1 [get_ports old]
set_property PACKAGE_PIN W5 [get_ports clk]
set_property PACKAGE_PIN U16 [get_ports {led[0]}]; # comment [x]
set_property -dict { PACKAGE_PIN E19   IOSTANDARD LVCMOS33 } [get_ports { led[1] }];#IO_L1
set_property -dict {IOSTANDARD LVCMOS33 PACKAGE_PIN V4} [get_ports "led[2]"]
set_property LOC T1 [get_ports led\[3\]]
set_property IOSTANDARD LVCMOS33 [get_ports clk]
set_property PACKAGE_PIN T2 [get_ports {a b}]
set_property PACKAGE_PIN T3 [get_ports -filter x]
set_property PACKAGE_PIN T4 [get_ports
create_clock -period 10 [get_ports clk]
)";

TEST(PinNames, Quartus) { EXPECT_EQ(names(Qsf, PinFileType::Qsf), "12=clk A7=led[0] B7=led[1] 3=wrapped 5=PIN_name "); }
TEST(PinNames, Ise) { EXPECT_EQ(names(Ucf, PinFileType::Ucf), "12=clk A7=led<0> B7=led<1> 33=wide "); }
TEST(PinNames, Vivado)
{
    EXPECT_EQ(names(Xdc, PinFileType::Xdc), "W5=clk U16=led[0] E19=led[1] V4=led[2] T1=led[3] ");
}

TEST(PinNames, NormalForm)
{
    EXPECT_EQ(normalPin("PIN_12"), "12");
    EXPECT_EQ(normalPin("P12"), "12");
    EXPECT_EQ(normalPin("12"), "12");
    EXPECT_EQ(normalPin("pin_p12"), "12");
    EXPECT_EQ(normalPin("a7"), "A7");
    EXPECT_EQ(normalPin("P"), "P");
    EXPECT_EQ(normalPin(""), "");
}

// Windows line ends change nothing, and no cut or damage may crash it.
TEST(PinNames, DamagedFiles)
{
    for (const auto &[text, type] : {std::pair<std::string, PinFileType>{Qsf, PinFileType::Qsf},
                                     {Ucf, PinFileType::Ucf}, {Xdc, PinFileType::Xdc}}) {
        std::string dos;
        for (char c : text)
            dos += c == '\n' ? std::string("\r\n") : std::string(1, c);
        EXPECT_EQ(names(dos, type), names(text, type));
        for (size_t i = 0; i < text.size(); ++i) {
            names(text.substr(0, i), type);
            names(text.substr(i), type);
            for (char c : {'"', '[', ']', ';', '\\', '\0'}) {
                std::string damaged = text;
                damaged[i] = c;
                names(damaged, type);
            }
        }
    }
}
