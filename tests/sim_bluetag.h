// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "bluetag.h"

// Answers like blueTag 2.1.2 with a board connected. What outlives the port is
// in State, as the port is opened again on the way to adapter operation.
class SimBlueTag : public properprobe::SerialLine {
public:
    struct State {
        properprobe::JtagPins pins{2, 3, 1, 0};
        properprobe::SwdPins swd{1, 0};
        std::vector<uint32_t> ids{0x3ba00477, 0x16410041};
        properprobe::Transport *chain = nullptr;
        std::string mode = "off"; // off, menu, jtag, swd (number expected), ask, key, leaving, adapter
        bool corrected = false;   // our firmware: leaves adapter operation, knows UART
        properprobe::UartPins uart{4, 5, 115200}, open;
        std::string typed;
        bool stuck = false;       // a search never ends
        int opened = 0;
        std::vector<uint8_t> packet; // unfinished
    };
    explicit SimBlueTag(State &s) : s_(s)
    {
        ++s_.opened;
        if (s_.mode == "leaving")
            s_.mode = "adapter";
    }
    void write(const std::string &text) override
    {
        for (char c : text)
            take(c);
    }
    std::string read(int) override
    {
        if (out_.empty() && s_.mode == "leaving")
            throw properprobe::TransportError("the serial port is gone");
        const std::string part = out_.substr(0, 50); // in pieces
        out_.erase(0, part.size());
        return part;
    }

private:
    void take(char c)
    {
        const std::string mode = s_.mode, prompt = "\r\n > ";
        if (mode == "off") {
            out_ += "\r\n GPIO 26 -> GND \r\n" + prompt;
            s_.mode = "menu";
        } else if (mode == "menu") {
            out_ += c;
            if (c == 'v')
                out_ += "\r\n\r\n Current version: 2.1.2\r\n" + prompt;
            else if (c == 'j' || c == 's') {
                out_ += "\r\n\r\n     Enter number of channels hooked up (Min 4, Max 16): ";
                s_.mode = c == 'j' ? "jtag" : "swd";
                number_.clear();
            } else if (c == 'u' && s_.corrected) {
                out_ += "\r\n\r\n     Listening on channels 0 to 15. Press any key to stop.\r\n\r\n";
                for (int i = 0; i < 2; ++i)
                    out_ += "     [ UART ]  TXD=CH" + std::to_string(s_.uart.txd) + "  Baud=115200  (measured 116198)\r\n";
                s_.mode = "listen";
            } else if (c == 't' && s_.corrected) {
                out_ += "\r\n\r\n     Enter TXD channel, RXD channel (or -) and baud rate, for example 0,1,115200: ";
                s_.typed.clear();
                s_.mode = "uart pins";
            } else
                out_ += "\r\n\r\n Unknown command \r\n" + prompt;
        } else if (mode == "listen") {
            out_ += "\r\n     Stopped.\r\n\r\n" + prompt.substr(2);
            s_.mode = "menu";
        } else if (mode == "uart pins") {
            if (c != '\r') {
                out_ += c;
                s_.typed += c;
                return;
            }
            s_.open = {-1, -1, 0};
            if (std::sscanf(s_.typed.c_str(), "%d,%d,%d", &s_.open.txd, &s_.open.rxd, &s_.open.baud) < 2)
                std::sscanf(s_.typed.c_str(), "%d,-,%d", &s_.open.txd, &s_.open.baud);
            out_ += "\r\n     Connected, Ctrl-] ends it.\r\n\r\n";
            s_.mode = "terminal";
        } else if (mode == "terminal") {
            if (c == '\x1d') {
                out_ += "\r\n\r\n     Disconnected.\r\n\r\n > ";
                s_.mode = "menu";
            } else if (s_.open == s_.uart)
                out_ += c == '\r' ? std::string("\r\nnucleo> ") : std::string(1, c);
        } else if (mode == "jtag" || mode == "swd") {
            number_ += c;
            if (number_ == "1")
                return;
            const int n = std::stoi(number_);
            out_ += number_ + "\r\n     Number of channels set to: " + number_ + "\r\n\r\n";
            for (const char *p : {"0.83", "50.00", "53.33"})
                out_ += std::string("\r     Progress: [####      ] ") + p + "%";
            if (s_.stuck)
                return;
            const auto &p = s_.pins;
            const bool found = mode == "swd" ? std::max(s_.swd.swclk, s_.swd.swdio) < n : std::max({p.tdi, p.tdo, p.tck, p.tms}) < n;
            if (!found) {
                out_ += "\r\n\r\n     No JTAG devices found. Please try again.\r\n\r\n" + prompt;
                s_.mode = "menu";
                return;
            }
            const auto ch = [](int i) { return "=CH" + std::to_string(i); };
            out_ += mode == "swd" ? "\r\n\r\n     [  Pinout  ]  SWDIO" + ch(s_.swd.swdio) + " SWCLK" + ch(s_.swd.swclk) + "\r\n\r\n"
                                  : "\r\n\r\n     [  Pinout  ]  TDI" + ch(p.tdi) + " TDO" + ch(p.tdo) + " TCK" + ch(p.tck) + " TMS" + ch(p.tms) + " TRST=N/A \r\n\r\n";
            for (size_t i = 0; i < (mode == "swd" ? 1 : s_.ids.size()); ++i) {
                char line[80];
                std::snprintf(line, sizeof line, "     [ Device %d ]  0x%08X (mfg: 'ARM Ltd')\r\n", int(i), unsigned(s_.ids[i]));
                out_ += line;
            }
            out_ += "\r\n\r\n Enable hardware OpenOCD mode for JTAG debugging? (y/n): ";
            s_.mode = "ask";
        } else if (mode == "ask") {
            out_ += c == 'y' ? "y\r\n\r\n Press any key to activate... \r\n\r\n" : "\r\n\r\n > ";
            s_.mode = c == 'y' ? "key" : "menu";
        } else if (mode == "key") {
            out_ += " -- Activated --\r\n\r\n";
            s_.mode = "leaving";
        } else if (mode == "adapter") {
            s_.packet.push_back(uint8_t(c));
            if (c == '\x0f' && s_.packet.size() == 1) {
                out_ += "\x01""BBIO1";
                s_.packet.clear();
                if (s_.corrected) {
                    out_ += "\r\n" + prompt;
                    s_.mode = "menu";
                }
                return;
            }
            if (s_.packet[0] != 5) {
                out_ += c == 0 ? "BBIO1" : c == 6 ? "OCD1" : "?";
                s_.packet.clear();
                return;
            }
            const size_t n = s_.packet.size() < 3 ? 0 : s_.packet[1] * 256u + s_.packet[2], bytes = (n + 7) / 8;
            if (s_.packet.size() < 3 + 2 * bytes || s_.packet.size() < 3)
                return;
            if (s_.packet.size() > 64 && s_.packet.size() % 64 < 40)
                throw std::logic_error("the real one loses the end of this");
            properprobe::Bits tms, tdi, tdo;
            for (size_t i = 0; i < n; ++i) {
                tdi.push_back(s_.packet[3 + i / 8 * 2] >> (i % 8) & 1);
                tms.push_back(s_.packet[4 + i / 8 * 2] >> (i % 8) & 1);
            }
            if (s_.chain)
                s_.chain->clock(tms, tdi, &tdo);
            std::string answer{'\x05', char(s_.packet.back()), char(n & 0xff)}; // as the firmware does it
            answer.resize(3 + bytes);
            for (size_t i = 0; i < tdo.size(); ++i)
                answer[3 + i / 8] = char(uint8_t(answer[3 + i / 8]) | tdo[i] << (i % 8));
            out_ += answer;
            s_.packet.clear();
        }
    }
    State &s_;
    std::string out_, number_;
};
