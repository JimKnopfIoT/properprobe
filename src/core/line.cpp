// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "line.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace properprobe {
namespace {

struct Decoded {
    std::vector<uint8_t> bytes;
    int bad = 0; // frames with a wrong stop bit or edges between the bits
};

// 8N1 from the start bit at `i`; `bit` is the number of samples per bit.
Decoded decodeFrom(const Bits &w, size_t i, double bit)
{
    Decoded d;
    while (true) {
        while (i < w.size() && !(w[i] == 0 && i > 0 && w[i - 1] == 1))
            ++i;
        if (double(i) + 10 * bit > double(w.size()))
            return d;
        const auto at = [&](double n) { return w[size_t(double(i) + n * bit)]; };
        uint8_t byte = 0;
        for (int b = 0; b < 8; ++b)
            byte = uint8_t(byte | (at(1.5 + b) << b));
        bool ok = at(0.5) == 0 && at(9.5) == 1;
        for (size_t k = i + 1; double(k) < double(i) + 9.5 * bit; ++k)
            if (w[k] != w[k - 1]) {
                const double n = double(k - i) / bit;
                ok = ok && std::abs(n - std::round(n)) * bit <= 1 + 0.025 * double(k - i); // the rate may be off a little
            }
        if (ok)
            d.bytes.push_back(byte);
        else
            ++d.bad;
        i += size_t(9.5 * bit); // within the stop bit
    }
}

// Only bytes whose position is certain: the start bit follows a pause longer
// than any run of ones within a frame, or every other position gives errors.
Decoded decodeWindow(const Bits &w, double bit)
{
    struct Start {
        size_t at;
        bool afterPause;
    };
    std::vector<Start> starts;
    size_t rise = 0;
    for (size_t i = 1; i < w.size(); ++i) {
        if (w[i] && !w[i - 1])
            rise = i;
        if (!w[i] && w[i - 1])
            starts.push_back({i, double(i - rise) > 9.5 * bit});
    }
    Decoded none;
    for (size_t s = 0; s < starts.size(); ++s) {
        Decoded d = decodeFrom(w, starts[s].at, bit);
        if (d.bad) {
            none.bad = 1;
            continue;
        }
        if (d.bytes.empty()) { // too close to the end to tell
            if (double(starts[s].at - starts[0].at) < 11.5 * bit)
                none.bad = 0;
            break;
        }
        if (starts[s].afterPause)
            return d;
        bool certain = true;
        for (size_t o = s + 1; o < starts.size() && double(starts[o].at - starts[s].at) < 9.5 * bit; ++o)
            certain = certain && decodeFrom(w, starts[o].at, bit).bad > 0;
        if (certain) {
            d.bytes.erase(d.bytes.begin()); // may be the rest of a frame before a pause
            return d;
        }
        // Undecided: go on behind the next pause, if there is one.
        while (s + 1 < starts.size() && !starts[s + 1].afterPause)
            ++s;
        none.bad = 0;
    }
    return none;
}

// Pulses shorter than `shortest` samples take the level around them.
Bits withoutBriefPulses(const Bits &w, size_t shortest)
{
    Bits out = w;
    size_t start = 0; // of the current level
    for (size_t i = 1; i < w.size(); ++i) {
        if (w[i] == w[i - 1])
            continue;
        if (start > 0 && i - start < shortest)
            std::fill(out.begin() + long(start), out.begin() + long(i), out[start - 1]);
        start = i;
    }
    return out;
}

} // namespace

void LineAnalyzer::add(Bits window, double step)
{
    if (std::abs(step - step_) > 0.03 * step_)
        windows_.clear();
    // A measured step differs a little every time.
    step_ += (step - step_) / double(windows_.size() + 1);
    windows_.push_back(std::move(window));
    if (windows_.size() > MaxWindows)
        windows_.erase(windows_.begin());
}

LineReport LineAnalyzer::report() const
{
    LineReport r;
    r.step = step_;
    std::vector<size_t> pulses, highs, lows, periods;
    for (const Bits &w : windows_) {
        r.seconds += double(w.size()) * step_;
        size_t last = 0, rise = 0;
        for (size_t i = 1; i < w.size(); ++i) {
            if (w[i] == w[i - 1])
                continue;
            ++r.edges;
            if (last) { // the first pulse began before the window
                pulses.push_back(i - last);
                (w[i - 1] ? highs : lows).push_back(i - last);
            }
            if (w[i]) {
                if (rise)
                    periods.push_back(i - rise);
                rise = i;
            }
            last = i;
        }
        if (!w.empty())
            r.level = w.back();
    }
    if (windows_.empty())
        return r;
    if (!r.edges) {
        r.kind = LineReport::Quiet;
        return r;
    }
    if (pulses.empty())
        return r;
    const auto middle = [](std::vector<size_t> &v) {
        std::sort(v.begin(), v.end());
        return v[v.size() / 2];
    };
    r.median = double(middle(pulses)) * step_;
    r.shortest = double(pulses.front()) * step_;
    // A clock may have single much shorter pulses in between.
    if (const size_t shortest = middle(pulses) / 50; shortest > 1 && pulses.front() < shortest) {
        highs.clear();
        periods.clear();
        for (const Bits &window : windows_) {
            const Bits w = withoutBriefPulses(window, shortest);
            size_t rise = 0, last = 0;
            for (size_t i = 1; i < w.size(); ++i) {
                if (w[i] == w[i - 1])
                    continue;
                if (last && w[i - 1])
                    highs.push_back(i - last);
                if (w[i]) {
                    if (rise)
                        periods.push_back(i - rise);
                    rise = i;
                }
                last = i;
            }
        }
    }
    const auto single = std::count_if(pulses.begin(), pulses.end(), [](size_t n) { return n <= 2; });
    const bool fast = pulses.size() >= 8 && size_t(single) * 4 > pulses.size();
    // Short pulses are fine as long as they come at regular, long intervals.
    if (periods.size() >= 4 && !highs.empty() && (!fast || middle(periods) >= 10)) {
        const size_t p = middle(periods);
        const auto tolerance = std::max<size_t>(1, p / 50);
        const auto equal = std::count_if(periods.begin(), periods.end(),
                                         [&](size_t n) { return n + tolerance >= p && n <= p + tolerance; });
        // Some periods may differ, e.g. when an interrupt delays the edge.
        if (size_t(equal) * 5 >= periods.size() * 4) {
            double sum = 0, high = 0;
            periods.erase(std::remove_if(periods.begin(), periods.end(),
                                         [&](size_t n) { return n + tolerance < p || n > p + tolerance; }),
                          periods.end());
            for (size_t n : periods)
                sum += double(n);
            for (size_t n : highs)
                high += double(n);
            r.kind = LineReport::Clock;
            r.frequency = double(periods.size()) / (sum * step_);
            r.duty = std::min(1.0, high / double(highs.size()) / (sum / double(periods.size())));
            return r;
        }
    }
    if (fast) {
        r.kind = LineReport::TooFast;
        return r;
    }
    // The slowest rate that explains all edges: with twice the rate the edges
    // would still lie between bits.
    for (int baud : {300, 600, 1200, 2400, 4800, 9600, 14400, 19200, 28800, 38400, 57600, 115200}) {
        const double bit = 1.0 / baud / step_;
        if (bit < 3)
            break;
        // The line idles high, so every low pulse lies within a frame and lasts
        // 1 to 9 bits. This uses all pulses; the decoder below picks the best
        // start in each window and alone would also accept noise.
        const auto fits = std::count_if(lows.begin(), lows.end(), [&](size_t n) {
            const double bits = std::round(double(n) / bit);
            return bits >= 1 && bits <= 9 && std::abs(double(n) - bits * bit) <= 1 + 0.025 * double(n);
        });
        if (lows.size() < 12 || size_t(fits) * 50 < lows.size() * 49)
            continue;
        std::vector<uint8_t> bytes;
        int bad = 0;
        for (const Bits &w : windows_) {
            const Decoded d = decodeWindow(w, bit);
            bytes.insert(bytes.end(), d.bytes.begin(), d.bytes.end());
            bad += d.bad;
        }
        const bool varied = std::any_of(bytes.begin(), bytes.end(), [&](uint8_t b) { return b != bytes[0]; });
        // Without pauses the bit length can be clear and the start of a byte not.
        std::vector<int> lengths;
        for (size_t n : lows)
            lengths.push_back(int(std::round(double(n) / bit)));
        std::sort(lengths.begin(), lengths.end());
        const auto kinds = std::unique(lengths.begin(), lengths.end()) - lengths.begin();
        const bool readable = bytes.size() >= 4 && varied && size_t(bad) * 20 <= bytes.size();
        const bool shape = bytes.size() < 4 && lows.size() >= 40 && kinds >= 3 && size_t(bad) * 20 <= windows_.size();
        if (!readable)
            bytes.clear();
        if (readable || shape) {
            r.kind = LineReport::Uart;
            r.baud = baud;
            r.bytes = std::move(bytes);
            return r;
        }
    }
    return r;
}

void I2cFinder::add(const Bits &scl, const Bits &sda)
{
    const size_t n = std::min(scl.size(), sda.size());
    Message m;
    bool inside = false;
    int bits = 0, value = 0;
    const auto finish = [&] {
        // Before a stop or a repeated start, SCL rises once more.
        if (inside && !m.bytes.empty() && bits == 1) {
            ++good_;
            if (messages_.size() < 1000)
                messages_.push_back(m);
        } else if (inside) {
            ++bad_;
        }
    };
    for (size_t i = 1; i < n; ++i) {
        if (scl[i] && scl[i - 1] && sda[i] != sda[i - 1]) {
            finish();
            const bool restart = inside;
            inside = !sda[i]; // falling: start, rising: stop
            m = {};
            m.start = i;
            m.restart = restart;
            bits = value = 0;
        } else if (scl[i] && !scl[i - 1] && inside) {
            if (bits < 8) {
                value = value << 1 | sda[i];
                ++bits;
            } else {
                m.bytes.push_back(uint8_t(value));
                m.acks.push_back(!sda[i]);
                bits = value = 0;
            }
        }
    }
}

std::string pinFunction(const std::string &entity, const std::string &port)
{
    // Default functions of the STM32F10x; (R) needs a remap by the firmware.
    static const std::map<std::string, std::string> f1{
        {"PA2", "USART2_TX"}, {"PA3", "USART2_RX"}, {"PA4", "SPI1_NSS"}, {"PA5", "SPI1_SCK"},
        {"PA6", "SPI1_MISO"}, {"PA7", "SPI1_MOSI"}, {"PA9", "USART1_TX"}, {"PA10", "USART1_RX"},
        {"JTMS", "SWDIO"}, {"JTCK", "SWCLK"},
        {"PA11", "USB_DM / CAN_RX"}, {"PA12", "USB_DP / CAN_TX"},
        {"PB6", "I2C1_SCL / USART1_TX (R)"}, {"PB7", "I2C1_SDA / USART1_RX (R)"},
        {"PB8", "I2C1_SCL (R) / CAN_RX (R)"}, {"PB9", "I2C1_SDA (R) / CAN_TX (R)"},
        {"PB10", "USART3_TX / I2C2_SCL"}, {"PB11", "USART3_RX / I2C2_SDA"},
        {"PB12", "SPI2_NSS"}, {"PB13", "SPI2_SCK"}, {"PB14", "SPI2_MISO"}, {"PB15", "SPI2_MOSI"},
        {"PC10", "USART3_TX (R)"}, {"PC11", "USART3_RX (R)"}};
    if (entity.rfind("STM32F10", 0) != 0)
        return {};
    const auto it = f1.find(port);
    return it == f1.end() ? std::string() : it->second;
}

} // namespace properprobe
