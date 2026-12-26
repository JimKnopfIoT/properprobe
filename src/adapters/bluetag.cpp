// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bluetag.h"

#include <algorithm>
#include <map>
#include <regex>
#include <thread>
#include <utility>

namespace properprobe {
namespace {

using Clock = std::chrono::steady_clock;
const std::string Prompt = " > ", Question = "): ", YesNo = "(y/n): ", Nothing = "Please try again.";

bool endsWith(const std::string &s, const std::string &end)
{
    return s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0;
}
[[noreturn]] void unexpected() { throw TransportError("the blueTag does not answer as expected"); }

} // namespace

BlueTag::BlueTag(Opener open) : open_(std::move(open)), line_(open_())
{
    // A zero is an unknown command in the menu, wakes it up after power-on, and
    // asks for the name in adapter operation.
    line_->write(std::string(1, '\0'));
    std::string s;
    const auto deadline = Clock::now() + std::chrono::seconds(4);
    for (;;) {
        if (s.find("Progress:") != std::string::npos)
            throw TransportError("the blueTag is still searching");
        if (Clock::now() > deadline)
            unexpected();
        const std::string part = line_->read(200);
        s += part;
        if (!part.empty())
            continue;
        if (endsWith(s, Prompt) || endsWith(s, "BBIO1"))
            break;
        line_->write(std::string(64, '\0')); // the rest of a packet that was cut off
    }
    adapter_ = endsWith(s, "BBIO1");
    if (adapter_)
        return;
    static const std::regex number("version: ([0-9.]+)");
    std::smatch m;
    s = ask("v", Prompt);
    if (!std::regex_search(s, m, number))
        unexpected();
    version_ = m[1];
}

BlueTag::~BlueTag()
{
    try {
        closeTerminal();
    } catch (const TransportError &) {
    }
}

std::string BlueTag::until(const std::string &end, int milliseconds)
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

std::string BlueTag::ask(const std::string &text, const std::string &end, int milliseconds)
{
    line_->write(text);
    std::string s = until(end, milliseconds);
    if (!endsWith(s, end))
        unexpected();
    return s;
}

void BlueTag::needMenu()
{
    if (!adapter_)
        return;
    // Corrected firmware goes back to the menu, 2.1.2 stays an adapter.
    line_->write("\x0f");
    adapter_ = !endsWith(until(Prompt, 500), Prompt);
    if (adapter_)
        throw TransportError("the blueTag works as an adapter, plug it in again to search");
}

// Stays at the question whether to go on as an adapter if something was found.
std::vector<BlueTag::Found> BlueTag::search(char command, int channels, const std::function<bool(double)> &progress)
{
    needMenu();
    if (channels < (command == 'j' ? 4 : 2) || channels > Channels)
        throw TransportError("the channels are out of range");
    ask(std::string(1, command), Question);
    line_->write(std::to_string(channels)); // without return, which would answer the next question
    std::string s;
    auto heard = Clock::now();
    while (!endsWith(s, YesNo) && s.find(Nothing) == std::string::npos) {
        const std::string part = line_->read(200);
        if (!part.empty())
            heard = Clock::now();
        else if (Clock::now() - heard > std::chrono::seconds(5))
            unexpected();
        s += part;
        // Only the last line of the progress matters, and there are many.
        if (const size_t at = s.rfind("%"), from = at == std::string::npos ? at : s.rfind(' ', at); from != std::string::npos) {
            if (progress && !progress(std::min(1.0, std::atof(s.c_str() + from) / 100)))
                return {};
            s.erase(0, at + 1);
        }
    }
    if (!endsWith(s, YesNo)) {
        while (!endsWith(s, Prompt)) {
            const std::string part = line_->read(1000);
            if (part.empty())
                unexpected();
            s += part;
        }
        return {};
    }
    Found f;
    const auto channel = [&](const std::string &name) {
        std::smatch m;
        return std::regex_search(s, m, std::regex(name + "=CH(\\d+)")) ? std::stoi(m[1]) : -1;
    };
    f.jtag = {channel("TDI"), channel("TDO"), channel("TCK"), channel("TMS")};
    f.swd = {channel("SWCLK"), channel("SWDIO")};
    static const std::regex id("Device \\d+ \\]\\s+0x([0-9A-Fa-f]{8})");
    for (std::sregex_iterator i(s.begin(), s.end(), id), end; i != end; ++i)
        f.ids.push_back(uint32_t(std::stoul((*i)[1], nullptr, 16)));
    return {f};
}

std::vector<BlueTag::Found> BlueTag::searchJtag(int channels, const std::function<bool(double)> &progress)
{
    const auto found = search('j', channels, progress);
    if (!found.empty())
        ask("n", Prompt);
    return found;
}

std::vector<BlueTag::Found> BlueTag::searchSwd(int channels, const std::function<bool(double)> &progress)
{
    const auto found = search('s', channels, progress);
    if (!found.empty())
        ask("n", Prompt);
    return found;
}

std::vector<UartPins> BlueTag::listenUart(int first, int last, double seconds, const std::function<bool(double)> &progress)
{
    needMenu();
    if (first < 0 || last < first || last >= Channels)
        throw TransportError("the channels are out of range");
    static const std::regex hit("TXD=CH(\\d+)  Baud=(\\d+) ");
    std::string s;
    line_->write("u");
    const auto start = Clock::now();
    const auto since = [](Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); };
    auto heard = Clock::time_point::max();
    std::map<int, std::map<int, int>> counts; // channel, baud rate
    const auto count = [&] {
        counts.clear();
        for (std::sregex_iterator i(s.begin(), s.end(), hit), end; i != end; ++i)
            if (const int channel = std::stoi((*i)[1]); channel >= first && channel <= last)
                ++counts[channel][std::stoi((*i)[2])];
    };
    while (since(start) < seconds && (heard == Clock::time_point::max() || since(heard) < 2)) { // others may follow
        s += line_->read(100);
        if (s.find("Unknown command") != std::string::npos) {
            until(Prompt, 500);
            throw TransportError("this firmware of the blueTag cannot find a UART");
        }
        count();
        if (heard == Clock::time_point::max() && !counts.empty())
            heard = Clock::now();
        if (progress && !progress(since(start) / seconds))
            break;
    }
    s += ask("x", Prompt);
    count();
    std::vector<UartPins> out;
    for (const auto &[channel, rates] : counts)
        out.push_back({channel, -1, std::max_element(rates.begin(), rates.end(), [](const auto &a, const auto &b) {
                                        return a.second < b.second;
                                    })->first});
    return out;
}

void BlueTag::openTerminal(const UartPins &pins)
{
    needMenu();
    ask("t", ": ");
    line_->write(std::to_string(pins.txd) + "," + (pins.rxd < 0 ? "-" : std::to_string(pins.rxd)) + "," + std::to_string(pins.baud) + "\r");
    // The board may already be talking.
    static const std::string ready = "ends it.\r\n\r\n";
    std::string s;
    const auto deadline = Clock::now() + std::chrono::seconds(2);
    while (s.find(ready) == std::string::npos) {
        if (Clock::now() > deadline)
            unexpected();
        s += line_->read(100);
    }
    terminal_ = true;
    early_ = s.substr(s.find(ready) + ready.size());
}

void BlueTag::closeTerminal()
{
    if (!terminal_)
        return;
    terminal_ = false;
    ask("\x1d", "Disconnected.\r\n\r\n" + Prompt);
}

void BlueTag::send(const std::string &text)
{
    std::string s = text;
    std::erase(s, '\x1d'); // would end the terminal
    if (!s.empty())
        line_->write(s);
}

std::string BlueTag::receive(int milliseconds)
{
    return early_.empty() ? line_->read(milliseconds) : std::exchange(early_, {});
}

void BlueTag::openJtag(int channels)
{
    if (!adapter_) {
        if (search('j', channels, {}).empty())
            throw TransportError("the blueTag finds no chip");
        ask("y", "activate... \r\n\r\n");
        line_->write(" ");
        const auto start = Clock::now();
        const auto late = [&](int seconds) { return Clock::now() - start > std::chrono::seconds(seconds); };
        try { // it leaves the USB after about 5 seconds
            while (!late(9))
                line_->read(200);
        } catch (const TransportError &) {
        }
        line_.reset();
        for (;; std::this_thread::sleep_for(std::chrono::milliseconds(100))) {
            try {
                line_ = open_();
                line_->write(std::string(1, '\0'));
                if (endsWith(until("BBIO1", 1000), "BBIO1"))
                    break;
            } catch (const TransportError &) {
                if (late(20))
                    throw;
            }
            line_.reset();
            if (late(20))
                unexpected();
        }
        adapter_ = true;
    }
    ask("\x06", "OCD1");
}

void BlueTag::clock(const Bits &tms, const Bits &tdi, Bits *tdo)
{
    // Its firmware loses a short rest that follows a full USB packet of 64 bytes at
    // once. So either everything fits into one, or 63 bytes are left for the last.
    const auto part = [](size_t left) -> size_t {
        return left <= 240 ? left : 240 + std::min<size_t>((left - 240) / 256, 6) * 256;
    };
    // It also puts the last byte of the data where the length should be repeated.
    if (!shiftBits(*line_, tms, tdi, tdo, part, false))
        unexpected();
}

namespace {

class BlueTagTransport : public Transport {
public:
    BlueTagTransport(BlueTag::Opener open, int channels) : device_(std::move(open)) { device_.openJtag(channels); }
    void clock(const Bits &tms, const Bits &tdi, Bits *tdo) override { device_.clock(tms, tdi, tdo); }

private:
    BlueTag device_;
};

} // namespace

std::string blueTagAddress(const JtagPins &pins)
{
    return std::to_string(pins.tdi) + "," + std::to_string(pins.tdo) + "," + std::to_string(pins.tck) + ","
        + std::to_string(pins.tms);
}

std::unique_ptr<Transport> openBlueTag(BlueTag::Opener open, int channels)
{
    return std::make_unique<BlueTagTransport>(std::move(open), channels);
}

std::unique_ptr<Transport> openBlueTag(const std::string &address)
{
    static const std::regex form("(\\d{1,2}),(\\d{1,2}),(\\d{1,2}),(\\d{1,2})");
    std::smatch m;
    if (!std::regex_match(address, m, form))
        throw TransportError("the blueTag needs its channels");
    int channels = 4;
    for (int i = 1; i < 5; ++i)
        channels = std::max(channels, std::stoi(m[i]) + 1);
    return openBlueTag([]() -> std::unique_ptr<SerialLine> {
        const auto ports = listSerialPorts(BlueTag::Vid, BlueTag::Pid);
        if (ports.size() != 1)
            throw TransportError(ports.empty() ? "blueTag not found" : "several blueTags are connected, leave only one");
        return openSerialPort(ports[0].path, 115200);
    }, channels);
}

} // namespace properprobe
