// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bus.h"

#include <algorithm>
#include <limits>
#include <numeric>

namespace properprobe {
namespace {

bool isDigit(char c) { return c >= '0' && c <= '9'; }

// If the names differ in one number only: the position of that number.
// Leading zeros are allowed, D01 and D10 belong together.
struct Numbered {
    size_t prefix = 0;
    std::vector<unsigned long> numbers;
};

bool split(const std::vector<std::string> &names, Numbered &out)
{
    if (names.size() < 2)
        return false;
    size_t p = 0;
    while (std::all_of(names.begin(), names.end(),
                       [&](const std::string &n) { return p < n.size() && n[p] == names[0][p]; }))
        ++p;
    while (p > 0 && isDigit(names[0][p - 1])) // D10 and D11 share a digit of the number
        --p;
    out.prefix = p;
    std::string rest;
    for (size_t i = 0; i < names.size(); ++i) {
        size_t e = p;
        while (e < names[i].size() && isDigit(names[i][e]))
            ++e;
        if (e == p || e - p > 9 || (i && names[i].substr(e) != rest))
            return false;
        rest = names[i].substr(e);
        out.numbers.push_back(std::stoul(names[i].substr(p, e - p)));
    }
    return true;
}

} // namespace

bool BusValue::allFloating() const
{
    return width > 0 && floating == (width >= 64 ? ~uint64_t(0) : (uint64_t(1) << width) - 1);
}

BusValue busValue(const std::vector<Level> &msbFirst)
{
    BusValue v;
    v.width = int(std::min(msbFirst.size(), MaxBusWidth));
    for (int i = 0; i < v.width; ++i) {
        const Level l = msbFirst[size_t(i)];
        v.ones = v.ones << 1 | uint64_t(isHigh(l));
        v.unknown = v.unknown << 1 | uint64_t(l == Level::Gap);
        v.floating = v.floating << 1 | uint64_t(l != Level::Gap && !isHigh(l) && !isLow(l));
    }
    return v;
}

BusValue busAt(const Capture &c, const std::vector<int> &tracks, double time)
{
    std::vector<Level> l;
    l.reserve(tracks.size());
    for (int t : tracks)
        l.push_back(c.at(t, time));
    return busValue(l);
}

double nextChange(const Capture &c, const std::vector<int> &tracks, double time)
{
    double next = std::numeric_limits<double>::infinity();
    for (int t : tracks) {
        const auto &changes = c.tracks().at(size_t(t)).changes;
        const size_t i = size_t(c.find(t, time) + 1);
        if (i < changes.size())
            next = std::min(next, changes[i].time);
    }
    return next;
}

std::string toString(const BusValue &v)
{
    if (v.width == 0 || v.unknown)
        return toString(Level::Gap);
    if (v.allFloating())
        return "Z";
    std::string s;
    for (int shift = (v.width - 1) / 4 * 4; shift >= 0; shift -= 4) {
        const unsigned mask = (1u << std::min(4, v.width - shift)) - 1;
        const unsigned z = unsigned(v.floating >> shift) & mask;
        s += z == mask ? 'Z' : z ? 'X' : "0123456789ABCDEF"[(v.ones >> shift) & mask];
    }
    return s;
}

std::optional<BusPattern> parseBusPattern(std::string text, int width)
{
    const size_t digits = size_t(std::max(width, 0) + 3) / 4;
    if (text.rfind("0x", 0) == 0)
        text.erase(0, 2);
    if (text.empty() || text.size() > digits || width > int(MaxBusWidth))
        return {};
    text.insert(0, digits - text.size(), '0');
    BusPattern p;
    bool any = false;
    for (size_t i = 0; i < digits; ++i) {
        char &c = text[i];
        if (c >= 'a' && c <= 'z')
            c = char(c - 'a' + 'A');
        const size_t v = std::string("0123456789ABCDEF").find(c);
        if (c != 'X' && v == std::string::npos)
            return {};
        for (int bit = 3; bit >= 0; --bit) {
            const int n = int(digits - 1 - i) * 4 + bit;
            const bool one = c != 'X' && ((v >> bit) & 1) != 0;
            if (n >= width) {
                if (one)
                    return {};
                continue;
            }
            p.kinds.push_back(c == 'X' ? TriggerKind::None : one ? TriggerKind::High : TriggerKind::Low);
            any = any || c != 'X';
        }
    }
    if (!any)
        return {};
    p.text = text;
    return p;
}

std::vector<int> busOrder(const std::vector<std::string> &names)
{
    std::vector<int> order(names.size());
    std::iota(order.begin(), order.end(), 0);
    Numbered n;
    if (split(names, n))
        std::stable_sort(order.begin(), order.end(),
                         [&](int a, int b) { return n.numbers[size_t(a)] > n.numbers[size_t(b)]; });
    return order;
}

std::string busName(const std::vector<std::string> &names)
{
    Numbered n;
    if (!split(names, n))
        return {};
    std::string s = names[0].substr(0, n.prefix);
    while (!s.empty() && std::string("_([<-. ").find(s.back()) != std::string::npos)
        s.pop_back();
    return s;
}

} // namespace properprobe
