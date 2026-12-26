// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jtagulator.h"

#include "tap.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <regex>
#include <thread>
#include <utility>

namespace properprobe {
namespace {

using Clock = std::chrono::steady_clock;

const std::string Main = "\n> ", Question = "]: ";

bool endsWith(const std::string &s, const std::string &end)
{
    return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}

int tries(int first, int last, int pins)
{
    int all = 1;
    for (int n = last - first + 1; pins > 0; --pins, --n)
        all *= n;
    return all;
}

void checkRange(int first, int last, int pins)
{
    if (first < 0 || last >= Jtagulator::Channels || last - first + 1 < pins)
        throw TransportError("not enough channels for a search");
}

std::vector<uint32_t> parseIds(const std::string &s)
{
    std::vector<uint32_t> out;
    static const std::regex id("Device ID #\\d+:[^(\r\n]*\\(0x([0-9A-Fa-f]{1,8})\\)");
    for (std::sregex_iterator i(s.begin(), s.end(), id), end; i != end; ++i)
        out.push_back(uint32_t(std::stoul((*i)[1], nullptr, 16)));
    return out;
}

} // namespace

bool PinReport::reliable() const
{
    return !ids.empty() && std::all_of(ids.begin(), ids.end(), [this](const IdVote &v) { return v.votes == reads; });
}

Jtagulator::Jtagulator(std::unique_ptr<SerialLine> line) : line_(std::move(line))
{
    // Characters that arrive while it starts can confuse its boot loader.
    line_->restart(2000);
    // It says nothing on its own. Ctrl-X leaves the modes for other programs,
    // which outlast a restart.
    const auto deadline = Clock::now() + std::chrono::seconds(6);
    for (int i = 0; Clock::now() < deadline; ++i) {
        line_->write(i % 4 == 3 ? "\x18" : "\r");
        const std::string s = until(Main, 700);
        if (s.find('\0') != std::string::npos) // still in JTAG operation, this is its answer to a wrong command
            line_->write("\x18");
        if (s.find("JTAG> ") != std::string::npos || s.find("GPIO> ") != std::string::npos)
            line_->write("M\r"); // the menu it is in after leaving such a mode
        else if (!endsWith(s, Main))
            continue;
        while (!line_->read(150).empty()) // answers to the earlier attempts
            ;
        static const std::regex name("JTAGulator FW ([^\r\n]+)");
        std::smatch m;
        const std::string info = ask("I\r", Main);
        if (!std::regex_search(info, m, name))
            break;
        version_ = m[1];
        return;
    }
    throw TransportError("this is not a JTAGulator, or it does not answer");
}

Jtagulator::~Jtagulator()
{
    if (!powered_)
        return;
    try {
        closeTerminal();
        closeJtag();
        menu(Menu::Main);
        ask("V\r", "): ");
        ask("0\r", Main);
    } catch (const TransportError &) {
        // Unplugged. Closing the port restarts it anyway.
    }
}

std::string Jtagulator::until(const std::string &end, int milliseconds)
{
    std::string s;
    const auto deadline = Clock::now() + std::chrono::milliseconds(milliseconds);
    while (!endsWith(s, end)) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (left <= 0)
            break;
        s += line_->read(int(left));
    }
    return s;
}

std::string Jtagulator::ask(const std::string &text, const std::string &end, int milliseconds)
{
    line_->write(text);
    const std::string s = until(end, milliseconds);
    if (!endsWith(s, end))
        throw TransportError("the JTAGulator does not answer as expected");
    return s;
}

const std::string &Jtagulator::prompt(Menu m)
{
    static const std::string jtag = "JTAG> ", swd = "SWD> ", uart = "UART> ";
    return m == Menu::Uart ? uart : m == Menu::Jtag ? jtag : m == Menu::Swd ? swd : Main;
}

void Jtagulator::menu(Menu m)
{
    if (m == menu_)
        return;
    if (menu_ != Menu::Main)
        ask("M\r", Main);
    menu_ = Menu::Main;
    if (m != Menu::Main)
        ask(m == Menu::Jtag ? "J\r" : m == Menu::Swd ? "S\r" : "U\r", prompt(m));
    menu_ = m;
}

void Jtagulator::setVoltage(double volts)
{
    if (!(volts >= 1.4 && volts <= 3.3))
        throw TransportError("the voltage must be between 1.4 and 3.3 V");
    menu(Menu::Main);
    char v[32];
    std::snprintf(v, sizeof v, "%d.%d", int(volts * 10 + 0.5) / 10, int(volts * 10 + 0.5) % 10); // always with a point
    ask("V\r", "): ");
    powered_ = true;
    if (ask(std::string(v) + "\r", Main).find(std::string("voltage set: ") + v) == std::string::npos)
        throw TransportError("the JTAGulator does not accept the voltage");
}

std::string Jtagulator::scan(const std::string &command, int first, int last, double all, int perDash,
                             const std::function<bool(double)> &progress)
{
    ask(command + "\r", Question);
    ask(std::to_string(first) + "\r", Question);
    ask(std::to_string(last) + "\r", Question);
    if (command == "B")
        ask("N\r", Question); // no known pins
    ask("N\r", "...");
    line_->write(" ");
    std::string s;
    auto heard = Clock::now();
    bool stopped = false;
    while (!endsWith(s, prompt(menu_))) {
        const std::string more = line_->read(100);
        if (!more.empty())
            heard = Clock::now();
        else if (Clock::now() - heard > std::chrono::seconds(10))
            throw TransportError("the JTAGulator does not answer as expected");
        s += more;
        const auto done = double(std::count(s.begin(), s.end(), '-')) * perDash;
        if (progress && !stopped && !progress(std::min(done / all, 1.0))) {
            line_->write("x");
            stopped = true;
        }
    }
    return s;
}

std::vector<JtagPins> Jtagulator::search(int first, int last, const std::function<bool(double)> &progress)
{
    checkRange(first, last, 3);
    menu(Menu::Jtag);
    const std::string s = scan("I", first, last, tries(first, last, 3), 100, progress);
    std::vector<JtagPins> out;
    static const std::regex hit("TDO: (\\d+)\\s+TCK: (\\d+)\\s+TMS: (\\d+)");
    for (std::sregex_iterator i(s.begin(), s.end(), hit), end; i != end; ++i) {
        const JtagPins p{-1, std::stoi((*i)[1]), std::stoi((*i)[2]), std::stoi((*i)[3])};
        if (std::find(out.begin(), out.end(), p) == out.end())
            out.push_back(p);
    }
    return out;
}

std::vector<JtagPins> Jtagulator::searchBypass(int first, int last, const std::function<bool(double)> &progress)
{
    checkRange(first, last, 4);
    menu(Menu::Jtag);
    const std::string s = scan("B", first, last, tries(first, last, 4), 10, progress);
    std::vector<JtagPins> out;
    static const std::regex hit("TDI: (\\d+)\\s+TDO: (\\d+)\\s+TCK: (\\d+)\\s+TMS: (\\d+)");
    for (std::sregex_iterator i(s.begin(), s.end(), hit), end; i != end; ++i)
        out.push_back({std::stoi((*i)[1]), std::stoi((*i)[2]), std::stoi((*i)[3]), std::stoi((*i)[4])});
    return out;
}

double Jtagulator::bypassSeconds(int first, int last) { return tries(first, last, 4) * 0.046; } // measured

std::vector<SwdPins> Jtagulator::searchSwd(int first, int last, const std::function<bool(double)> &progress)
{
    checkRange(first, last, 2);
    menu(Menu::Swd);
    const std::string s = scan("I", first, last, tries(first, last, 2), 30, progress);
    std::vector<SwdPins> out;
    static const std::regex hit("SWDIO: (\\d+)\\s+SWCLK: (\\d+)");
    for (std::sregex_iterator i(s.begin(), s.end(), hit), end; i != end; ++i)
        out.push_back({std::stoi((*i)[2]), std::stoi((*i)[1])});
    return out;
}

std::vector<UartPins> Jtagulator::listenUart(int first, int last, double seconds, const std::function<bool(double)> &progress)
{
    checkRange(first, last, 1);
    menu(Menu::Uart);
    ask("T\r", Question);
    ask(std::to_string(first) + "\r", Question);
    ask(std::to_string(last) + "\r", Question);
    ask("Y\r", "..."); // clocks and the like are not of interest
    line_->write(" ");
    std::string s;
    static const std::regex hit("TXD: (\\d+)\\s+Baud \\(Measured\\): \\d+\\s+Baud \\(Best Fit\\): (\\d+)\\s");
    const auto start = Clock::now();
    const auto since = [](Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); };
    auto heard = Clock::time_point::max();
    while (since(start) < seconds && (heard == Clock::time_point::max() || since(heard) < 2)) { // others may follow
        s += line_->read(100);
        if (heard == Clock::time_point::max() && std::regex_search(s, hit))
            heard = Clock::now();
        if (progress && !progress(since(start) / seconds))
            break;
    }
    line_->write("x");
    s += until(prompt(menu_), 5000);
    if (!endsWith(s, prompt(menu_)))
        throw TransportError("the JTAGulator does not answer as expected");

    std::map<int, std::map<int, int>> counts; // channel, baud rate
    for (std::sregex_iterator i(s.begin(), s.end(), hit), end; i != end; ++i)
        ++counts[std::stoi((*i)[1])][std::stoi((*i)[2])];
    std::vector<UartPins> out;
    for (const auto &[channel, rates] : counts)
        out.push_back({channel, -1, std::max_element(rates.begin(), rates.end(), [](const auto &a, const auto &b) {
                                        return a.second < b.second;
                                    })->first});
    return out;
}

void Jtagulator::openTerminal(const UartPins &pins)
{
    if (pins.baud > MaxBaud)
        throw TransportError("the baud rate is too high for the JTAGulator");
    menu(Menu::Uart);
    ask("P\r", Question);
    ask(std::to_string(pins.txd) + "\r", Question);
    ask((pins.rxd < 0 ? "X" : std::to_string(pins.rxd)) + "\r", Question);
    ask(std::to_string(pins.baud) + "\r", Question);
    line_->write("N\r"); // no local echo
    // The board may already be talking. What is sent in the first 50 ms gets lost.
    static const std::string ready = "exit...\r\n";
    std::string s;
    const auto deadline = Clock::now() + std::chrono::seconds(3);
    while (s.find(ready) == std::string::npos) {
        if (Clock::now() > deadline)
            throw TransportError("the JTAGulator does not answer as expected");
        s += line_->read(100);
    }
    terminal_ = true;
    early_ = s.substr(s.find(ready) + ready.size()) + until("\x18", 100);
}

void Jtagulator::closeTerminal()
{
    for (int i = 0; terminal_ && i < 6; ++i) {
        line_->write("\x18"); // sometimes one gets lost
        terminal_ = !endsWith(until(prompt(menu_), 700), prompt(menu_));
    }
    if (terminal_)
        throw TransportError("the JTAGulator does not answer as expected");
    while (!line_->read(20).empty()) // answers to more than one
        ;
}

std::string Jtagulator::receive(int milliseconds)
{
    return early_.empty() ? line_->read(milliseconds) : std::exchange(early_, {});
}

void Jtagulator::openJtag(const JtagPins &pins)
{
    menu(Menu::Jtag);
    ask("O\r", Question);
    for (int channel : {pins.tdi, pins.tdo, pins.tck})
        ask(std::to_string(channel) + "\r", Question);
    const std::string s = ask(std::to_string(pins.tms) + "\r", "\"\r\n"); // ends with an example in quotes
    if (s.find("Entering OpenOCD mode") == std::string::npos)
        throw TransportError("the JTAGulator does not accept the channels");
    shifting_ = true;
    until("\x18", 150); // until it listens
}

void Jtagulator::closeJtag()
{
    for (int i = 0; shifting_ && i < 6; ++i) {
        line_->write("\x18"); // sometimes one gets lost
        shifting_ = !endsWith(until(prompt(menu_), 700), prompt(menu_));
    }
    if (shifting_)
        throw TransportError("the JTAGulator does not answer as expected");
}

void Jtagulator::clock(const Bits &tms, const Bits &tdi, Bits *tdo)
{
    const auto part = [](size_t left) { return std::min<size_t>(left, 2048); }; // fits into its receive buffer
    if (!shiftBits(*line_, tms, tdi, tdo, part, true))
        throw TransportError("the JTAGulator does not answer as expected");
}

bool shiftBits(SerialLine &line, const Bits &tms, const Bits &tdi, Bits *tdo, size_t (*part)(size_t left), bool wholeHead)
{
    if (tdo)
        tdo->clear();
    for (size_t at = 0, n; at < tms.size(); at += n) {
        n = part(tms.size() - at);
        const size_t bytes = (n + 7) / 8;
        std::string out{'\x05', char(n >> 8), char(n & 0xff)};
        const std::string head = out;
        for (size_t i = 0; i < bytes; ++i) {
            int d = 0, m = 0;
            for (size_t k = 0; k < 8 && i * 8 + k < n; ++k) {
                d |= tdi[at + i * 8 + k] << k;
                m |= tms[at + i * 8 + k] << k;
            }
            out += {char(d), char(m)};
        }
        line.write(out);
        std::string in;
        const auto deadline = Clock::now() + std::chrono::seconds(3);
        while (in.size() < bytes + 3) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
            if (left <= 0)
                return false;
            in += line.read(int(left));
        }
        if (in.size() > bytes + 3 || (wholeHead ? in.compare(0, 3, head) != 0 : in[0] != head[0] || in[2] != head[2]))
            return false;
        for (size_t i = 0; tdo && i < n; ++i)
            tdo->push_back(uint8_t(in[3 + i / 8]) >> (i % 8) & 1);
    }
    return true;
}

namespace {

class JtagulatorTransport : public Transport {
public:
    JtagulatorTransport(std::unique_ptr<SerialLine> line, double volts, const JtagPins &pins) : device_(std::move(line))
    {
        device_.setVoltage(volts);
        device_.openJtag(pins);
    }
    void clock(const Bits &tms, const Bits &tdi, Bits *tdo) override { device_.clock(tms, tdi, tdo); }

private:
    Jtagulator device_;
};

} // namespace

std::string jtagulatorAddress(const std::string &serial, double volts, const JtagPins &pins)
{
    char v[32];
    std::snprintf(v, sizeof v, "%d.%d", int(volts * 10 + 0.5) / 10, int(volts * 10 + 0.5) % 10);
    return serial + "@" + v + ":" + std::to_string(pins.tdi) + "," + std::to_string(pins.tdo) + "," + std::to_string(pins.tck) + ","
        + std::to_string(pins.tms);
}

std::unique_ptr<Transport> openJtagulator(std::unique_ptr<SerialLine> line, double volts, const JtagPins &pins)
{
    return std::make_unique<JtagulatorTransport>(std::move(line), volts, pins);
}

std::unique_ptr<Transport> openJtagulator(const std::string &address)
{
    static const std::regex form("(.*)@(\\d)\\.(\\d):(\\d{1,2}),(\\d{1,2}),(\\d{1,2}),(\\d{1,2})");
    std::smatch m;
    if (!std::regex_match(address, m, form))
        throw TransportError("the JTAGulator needs its voltage and channels");
    const auto n = [&](int i) { return std::stoi(m[i]); };
    for (const auto &p : listSerialPorts(Jtagulator::Vid, Jtagulator::Pid))
        if (m[1].length() == 0 || p.serial == m[1])
            return openJtagulator(openSerialPort(p.path, 115200), n(2) + n(3) / 10.0, {n(4), n(5), n(6), n(7)});
    throw TransportError("JTAGulator not found");
}

void Jtagulator::send(const std::string &text)
{
    std::string s = text;
    std::erase(s, '\x18'); // would end the terminal
    line_->write(s);
}

int UartFinder::findRxd(const UartPins &pins, int first, int last, std::string *sample, const std::function<bool(double)> &progress)
{
    const auto collect = [&](int milliseconds) {
        const auto deadline = Clock::now() + std::chrono::milliseconds(milliseconds);
        std::string s;
        while (Clock::now() < deadline)
            s += receive(20);
        return s;
    };
    const auto answers = [&](int rounds, bool ask) { // in how many of the rounds something came
        int n = 0;
        for (int i = 0; i < rounds && n == i; ++i) {
            while (!receive(30).empty())
                ;
            if (ask)
                send("\r");
            n += !collect(150).empty();
        }
        return n;
    };
    openTerminal({pins.txd, -1, pins.baud});
    const std::string heard = collect(1500);
    const bool always = answers(4, false) == 4;
    closeTerminal();
    if (sample)
        *sample = heard;
    if (always)
        return -1; // an answer could not be told apart
    for (int c = first; c <= last; ++c) {
        if (c == pins.txd)
            continue;
        if (progress && !progress(double(c - first) / (last - first + 1)))
            break;
        openTerminal({pins.txd, c, pins.baud});
        const bool found = answers(5, true) == 5;
        closeTerminal();
        if (found)
            return c;
    }
    return -1;
}

std::vector<uint32_t> Jtagulator::readIds(const JtagPins &pins)
{
    menu(Menu::Jtag);
    ask("D\r", Question);
    ask(std::to_string(pins.tdo) + "\r", Question);
    ask(std::to_string(pins.tck) + "\r", Question);
    return parseIds(ask(std::to_string(pins.tms) + "\r", prompt(menu_)));
}

std::vector<uint32_t> Jtagulator::readSwdId(const SwdPins &pins)
{
    menu(Menu::Swd);
    ask("D\r", Question);
    ask(std::to_string(pins.swdio) + "\r", Question);
    return parseIds(ask(std::to_string(pins.swclk) + "\r", prompt(menu_)));
}

std::string Jtagulator::testChain(const JtagPins &pins)
{
    menu(Menu::Jtag);
    ask("T\r", Question);
    for (int channel : {pins.tdi, pins.tdo, pins.tck})
        ask(std::to_string(channel) + "\r", Question);
    return ask(std::to_string(pins.tms) + "\r", prompt(menu_), 10000);
}

static int countedChips(const std::string &s)
{
    static const std::regex counted("detected: (\\d+)");
    std::smatch m;
    return std::regex_search(s, m, counted) ? std::stoi(m[1]) : 0;
}

int Jtagulator::testBypass(const JtagPins &pins)
{
    const std::string s = testChain(pins);
    return s.find("\nMatch!") != std::string::npos ? countedChips(s) : -1;
}

int Jtagulator::findTdi(const JtagPins &pins, int first, int last, const std::function<bool(double)> &progress)
{
    int maybe = -1; // chips were counted, but the data came back wrong
    for (int c = first; c <= last; ++c) {
        if (c == pins.tdo || c == pins.tck || c == pins.tms)
            continue;
        if (progress && !progress(double(c - first) / (last - first + 1)))
            break;
        const std::string s = testChain({c, pins.tdo, pins.tck, pins.tms});
        if (s.find("\nMatch!") != std::string::npos)
            return c;
        if (maybe < 0 && countedChips(s) > 0)
            maybe = c;
    }
    return maybe;
}

PinReport Jtagulator::judge(const JtagPins &pins, int reads)
{
    std::vector<std::vector<uint32_t>> all;
    for (int i = 0; i < reads; ++i)
        all.push_back(readIds(pins));
    PinReport r = vote(all);
    r.pins = pins;
    return r;
}

PinReport Jtagulator::judge(const SwdPins &pins, int reads)
{
    std::vector<std::vector<uint32_t>> all;
    for (int i = 0; i < reads; ++i)
        all.push_back(readSwdId(pins));
    return vote(all);
}

PinReport Jtagulator::vote(const std::vector<std::vector<uint32_t>> &all)
{
    std::map<size_t, int> lengths;
    for (const auto &ids : all)
        ++lengths[ids.size()];
    PinReport r{{}, {}, int(all.size())};
    const auto more = [](const auto &a, const auto &b) { return a.second < b.second; };
    const size_t chips = lengths.empty() ? 0 : std::max_element(lengths.begin(), lengths.end(), more)->first;
    for (size_t k = 0; k < chips; ++k) {
        std::map<uint32_t, int> votes;
        for (const auto &ids : all)
            if (k < ids.size())
                ++votes[ids[k]];
        const auto best = std::max_element(votes.begin(), votes.end(), more);
        r.ids.push_back({best->first, best->second});
    }
    return r;
}

// ---- simulation

void SimJtagulator::write(const std::string &text)
{
    if (silent)
        return;
    for (const char c : text) {
        if (state_ == "openocd") {
            shift(uint8_t(c));
        } else if (state_ == "terminal") {
            hear(c);
        } else if (state_ == "listening") {
            out_ += "\r\nUART TXD scan complete.\r\n\nUART> ";
            state_ = "uart";
        } else if (state_ == "ready" && kind_ == 'T') {
            out_ += "\r\nNote: This scan will continuously monitor all channels for UART\r\nactivity until aborted.\r\n"
                    "JTAGulating! Press any key to abort...\r\n";
            state_ = "listening";
        } else if (state_ == "searching") {
            left_ = 0;
            out_ += kind_ == 'B' ? "\r\nBYPASS scan aborted!" : "\r\nIDCODE scan aborted!";
            state_ = kind_ == 'S' ? "swd" : "jtag";
            out_ += kind_ == 'S' ? "\r\n\nSWD> " : "\r\n\nJTAG> ";
        } else if (state_ == "ready") {
            out_ += "\r\nJTAGulating! Press any key to abort...\r\n";
            left_ = tries_;
            state_ = "searching";
        } else if (c == '\r') {
            line(std::exchange(in_, {}));
        } else if (c >= ' ') {
            in_ += c;
        }
    }
}

std::string SimJtagulator::read(int milliseconds)
{
    if (out_.empty() && state_ == "searching")
        idle();
    const auto now = Clock::now();
    if (chatty && volts_ > 0 && now - spoke_ > std::chrono::seconds(1)) {
        if (state_ == "terminal" && open_.txd == uart.txd) {
            out_ += open_.baud == uart.baud ? "uptime 42 s\r\n" : "\xe6\x80\x98";
            spoke_ = now;
        } else if (state_ == "listening" && uart.txd >= first_ && uart.txd <= last_) {
            out_ += "-\r\nTXD: " + std::to_string(uart.txd) + "\r\nBaud (Measured): " + std::to_string(uart.baud + uart.baud / 150)
                + "\r\nBaud (Best Fit): " + std::to_string(uart.baud) + "\r\n--";
            spoke_ = now;
        }
    }
    if (out_.empty())
        std::this_thread::sleep_for(std::chrono::milliseconds(std::min(milliseconds, 20)));
    // In pieces, as from a real port.
    const std::string s = out_.substr(0, 64);
    out_.erase(0, s.size());
    return s;
}

void SimJtagulator::shift(uint8_t c)
{
    if (packet_.empty() && c == 0x18) {
        out_ += "\r\nOpenOCD mode complete.\r\n\nJTAG> ";
        state_ = "jtag";
        return;
    }
    if (packet_.empty() && c != 5) {
        out_ += '\0';
        return;
    }
    packet_.push_back(c);
    const size_t n = packet_.size() < 3 ? 0 : packet_[1] * 256u + packet_[2];
    if (packet_.size() < 3 || packet_.size() < 3 + (n + 7) / 8 * 2)
        return;
    Bits tms, tdi, tdo;
    for (size_t i = 0; i < n; ++i) {
        tdi.push_back(packet_[3 + i / 8 * 2] >> (i % 8) & 1);
        tms.push_back(packet_[4 + i / 8 * 2] >> (i % 8) & 1);
    }
    if (chain && volts_ > 0 && right(values_, true))
        chain->clock(tms, tdi, &tdo);
    out_.append(packet_.begin(), packet_.begin() + 3);
    out_.resize(out_.size() + (n + 7) / 8);
    for (size_t i = 0; i < tdo.size(); ++i)
        out_[out_.size() - (n + 7) / 8 + i / 8] |= char(tdo[i] << (i % 8));
    packet_.clear();
}

void SimJtagulator::hear(char c)
{
    if (c == '\x18') {
        out_ += "\r\nUART passthrough complete.\r\n\nUART> ";
        state_ = "uart";
    } else if (volts_ > 0 && open_ == uart) {
        out_ += c == '\r' ? "\r\nlogin: " : std::string(1, c);
    }
}

bool SimJtagulator::right(const std::vector<int> &v, bool withTdi) const
{
    return volts_ > 0 && !switched_ && v == (withTdi ? std::vector{pins.tdi, pins.tdo, pins.tck, pins.tms} : std::vector{pins.tdo, pins.tck, pins.tms});
}

std::string SimJtagulator::swdAnswer()
{
    if (!swd || volts_ <= 0)
        return {};
    switched_ = true;
    return "\r\nDevice ID #1: 0001 1011101000000001 01000111011 1 (0x1BA01477)\r\n";
}

void SimJtagulator::idle()
{
    const int step = kind_ == 'B' ? 10 : kind_ == 'S' ? 30 : 100;
    if (pause)
        std::this_thread::sleep_for(std::chrono::microseconds(pause * step * 10));
    left_ -= step;
    if (left_ >= 0)
        out_ += "-";
    if (left_ > 0)
        return;
    const auto in = [this](int c) { return c >= first_ && c <= last_; };
    const auto n = [](int v) { return std::to_string(v); };
    const std::string three = "\r\nTDO: " + n(pins.tdo) + "\r\nTCK: " + n(pins.tck) + "\r\nTMS: " + n(pins.tms) + "\r\n";
    const bool clocked = in(pins.tck) && in(pins.tms);
    std::string found;
    if (kind_ == 'S' && clocked) {
        if (const std::string id = swdAnswer(); !id.empty())
            found = "\r\nSWDIO: " + n(pins.tms) + "\r\nSWCLK: " + n(pins.tck) + "\r\n" + id;
    } else if (clocked && in(pins.tdo) && volts_ > 0 && !switched_) {
        if (kind_ == 'I' && !ids.empty())
            found = "\r\nTDI: N/A" + three + listIds();
        else if (kind_ == 'B' && in(pins.tdi))
            found = "\r\nTDI: " + n(pins.tdi) + three + "Number of devices detected: " + n(ids.empty() ? chips : int(ids.size())) + "\r\n";
    }
    out_ += found.empty() ? "\r\nNo target device(s) found!\r\n" : found;
    out_ += kind_ == 'B' ? "BYPASS scan complete.\r\n\n" : "IDCODE scan complete.\r\n\n";
    out_ += kind_ == 'S' ? "SWD> " : "JTAG> ";
    state_ = kind_ == 'S' ? "swd" : "jtag";
}

std::string SimJtagulator::listIds()
{
    // Crosstalk: every rising edge of TDO makes the chip see one clock too many.
    const bool disturbed = noise && ++readings_ % noise == 0;
    std::string s;
    size_t at = 0;
    bool before = true;
    const auto bit = [&](size_t i) { return i >= ids.size() * 32 || (ids[i / 32] >> (i % 32) & 1); };
    for (size_t k = 0; k < ids.size(); ++k) {
        uint32_t v = 0;
        for (int i = 0; i < 32; ++i, ++at) {
            if (disturbed && bit(at) && !before)
                ++at;
            before = bit(at);
            v |= uint32_t(before) << i;
        }
        if (!(v & 1))
            break; // the firmware stops at the first invalid one
        char line[64];
        std::snprintf(line, sizeof line, "Device ID #%zu: 0000 (0x%08X)\r\n", k + 1, v);
        s += line;
    }
    return s;
}

void SimJtagulator::line(const std::string &s)
{
    out_ += s + "\r\r\n";
    const auto number = [&] { return std::atoi(s.c_str()); };
    const auto question = [&](const std::string &pin) { out_ += "Enter " + pin + " pin [0]: "; };
    if (state_ == "off") {
        out_ += "Welcome to JTAGulator. Press 'H' for available commands.\r\n\n> ";
        state_ = "main";
    } else if (state_ == "main") {
        if (s == "I") {
            out_ += "JTAGulator FW 1.12\r\nDesigned by Joe Grand, Grand Idea Studio, Inc.\r\n\n> ";
        } else if (s == "V") {
            out_ += "Current target I/O voltage: Undefined\r\nEnter new target I/O voltage (1.4 - 3.3, 0 for off): ";
            state_ = "volts";
        } else if (s == "J") {
            out_ += "\nJTAG> ";
            state_ = "jtag";
        } else if (s == "S") {
            out_ += "\nSWD> ";
            state_ = "swd";
        } else if (s == "U") {
            out_ += "\nUART> ";
            state_ = "uart";
        } else {
            out_ += "?\r\n\n> ";
        }
    } else if (state_ == "volts") {
        volts_ = (s.empty() ? 0 : s[0] - '0') + (s.size() > 2 ? (s[2] - '0') / 10.0 : 0);
        out_ += volts_ > 0 ? "New target I/O voltage set: " + s + "\r\nWarning: Ensure VADJ is NOT connected to target!\r\n\n> "
                           : "Target I/O voltage off\r\n\n> ";
        state_ = "main";
    } else if (state_ == "jtag") {
        values_.clear();
        if (s == "M") {
            out_ += "\n> ";
            state_ = "main";
        } else if (s == "I" || s == "B") {
            kind_ = s[0];
            out_ += "Enter starting channel [0]: ";
            state_ = "first";
        } else if (s == "D") {
            question("TDO");
            state_ = "ids";
        } else if (s == "T" || s == "O") {
            question("TDI");
            state_ = s == "T" ? "test" : "ocd";
        } else {
            out_ += "?\r\n\nJTAG> ";
        }
    } else if (state_ == "ocd") {
        values_.push_back(number());
        if (values_.size() < 4)
            return question(values_.size() == 1 ? "TDO" : values_.size() == 2 ? "TCK" : "TMS");
        out_ += "Entering OpenOCD mode! Press Ctrl-X to exit...\r\n\nExample: openocd -c \"transport select jtag\"\r\n";
        state_ = "openocd";
    } else if (state_ == "uart") {
        values_.clear();
        if (s == "M") {
            out_ += "\n> ";
            state_ = "main";
        } else if (s == "T") {
            kind_ = 'T';
            out_ += "Note: UART pin naming is from the target's perspective.\r\nEnter starting channel [0]: ";
            state_ = "first";
        } else if (s == "P") {
            question("TXD");
            state_ = "pass";
        } else {
            out_ += "?\r\n\nUART> ";
        }
    } else if (state_ == "pass") {
        values_.push_back(s == "X" ? -1 : number());
        if (values_.size() == 1)
            return question("RXD");
        if (values_.size() == 2) {
            out_ += "Enter baud rate [0]: ";
        } else if (values_.size() == 3) {
            open_ = {values_[0], values_[1], values_[2]};
            out_ += "Enable local echo? [y/N]: ";
        } else {
            out_ += "Entering UART passthrough! Press Ctrl-X to exit...\r\n";
            state_ = "terminal";
        }
    } else if (state_ == "standard") {
        out_ += "Press spacebar to begin (any other key besides Enter to abort)...";
        state_ = "ready";
    } else if (state_ == "swd") {
        values_.clear();
        if (s == "M") {
            out_ += "\n> ";
            state_ = "main";
        } else if (s == "I") {
            kind_ = 'S';
            out_ += "Warning: The JTAGulator's front-end circuitry is incompatible w/\r\nmany SWD-based target devices.\r\n\n"
                    "Enter starting channel [0]: ";
            state_ = "first";
        } else if (s == "D") {
            question("SWDIO");
            state_ = "swdid";
        } else {
            out_ += "?\r\n\nSWD> ";
        }
    } else if (state_ == "swdid") {
        values_.push_back(number());
        if (values_.size() < 2)
            return question("SWCLK");
        const std::string id = values_ == std::vector{pins.tms, pins.tck} ? swdAnswer() : std::string();
        out_ += (id.empty() ? "No target device(s) found!\r\n" : id) + "\r\nIDCODE listing complete.\r\n\nSWD> ";
        state_ = "swd";
    } else if (state_ == "known") {
        out_ += "Possible permutations: " + std::to_string(tries_) + "\r\n\nBring channels LOW before each permutation? [y/N]: ";
        state_ = "low";
    } else if (state_ == "first") {
        first_ = number();
        out_ += "Enter ending channel [0]: ";
        state_ = "last";
    } else if (state_ == "last") {
        last_ = number();
        if (kind_ == 'T') {
            out_ += "\nIgnore non-standard baud rates? [y/N]: ";
            state_ = "standard";
            return;
        }
        tries_ = tries(first_, last_, kind_ == 'B' ? 4 : kind_ == 'S' ? 2 : 3);
        if (kind_ == 'B') {
            out_ += "Are any pins already known? [y/N]: ";
            state_ = "known";
            return;
        }
        out_ += "Possible permutations: " + std::to_string(tries_) + "\r\n\nBring channels LOW before each permutation? [y/N]: ";
        state_ = "low";
    } else if (state_ == "low") {
        out_ += "Press spacebar to begin (any other key besides Enter to abort)...";
        state_ = "ready";
    } else if (state_ == "ids") {
        values_.push_back(number());
        if (values_.size() < 3)
            return question(values_.size() == 1 ? "TCK" : "TMS");
        out_ += (right(values_, false) ? listIds() : "No target device(s) found!\r\n") + "\r\nIDCODE listing complete.\r\n\nJTAG> ";
        state_ = "jtag";
    } else if (state_ == "test") {
        values_.push_back(number());
        if (values_.size() < 4)
            return question(values_.size() == 1 ? "TDO" : values_.size() == 2 ? "TCK" : "TMS");
        if (right(values_, true))
            out_ += "Number of devices detected: " + std::to_string(ids.empty() ? chips : int(ids.size())) + (noise == 1 ? "\r\nNo Match!" : "\r\nMatch!") + "\r\n\nJTAG> ";
        else
            out_ += "Number of devices detected: 0\r\nNo target device(s) found!\r\n\nJTAG> ";
        state_ = "jtag";
    }
}

} // namespace properprobe
