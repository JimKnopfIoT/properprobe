// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pinnames.h"

#include <algorithm>

namespace properprobe {
namespace {

std::string upper(std::string s)
{
    for (char &c : s)
        if (c >= 'a' && c <= 'z')
            c = char(c - 'a' + 'A');
    return s;
}

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

// Splits at white space and separators. "..." stays together, without quotes.
std::vector<std::string> words(const std::string &s, const std::string &separators)
{
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        if (isSpace(s[i]) || separators.find(s[i]) != std::string::npos) {
            ++i;
            continue;
        }
        size_t e;
        if (s[i] == '"') {
            e = std::min(s.find('"', i + 1), s.size());
            out.push_back(s.substr(i + 1, e - i - 1));
            ++e;
        } else {
            e = i;
            while (e < s.size() && !isSpace(s[e]) && separators.find(s[e]) == std::string::npos)
                ++e;
            out.push_back(s.substr(i, e - i));
        }
        i = e;
    }
    return out;
}

// Value after a keyword, empty if there is none.
std::string after(const std::vector<std::string> &w, std::initializer_list<const char *> keys)
{
    for (size_t i = 0; i + 1 < w.size(); ++i)
        for (const char *k : keys)
            if (upper(w[i]) == k)
                return w[i + 1];
    return {};
}

PinName fromQsf(const std::string &line)
{
    std::vector<std::string> w = words(line, "");
    if (w.empty() || w[0] != "set_location_assignment")
        return {};
    w.erase(std::find_if(w.begin(), w.end(), [](const std::string &s) { return s[0] == '#'; }), w.end());
    PinName n;
    n.signal = after(w, {"-TO"});
    for (const std::string &s : w)
        if (upper(s).rfind("PIN_", 0) == 0 && s != n.signal)
            n.pin = s;
    return n;
}

PinName fromUcf(const std::string &statement)
{
    const std::vector<std::string> w = words(statement, "=|,");
    if (w.size() < 4 || upper(w[0]) != "NET")
        return {};
    return {after({w.begin() + 2, w.end()}, {"LOC"}), w[1]};
}

PinName fromXdc(const std::string &line)
{
    const size_t ports = line.find("get_ports");
    if (ports == std::string::npos || line.find("set_property") != line.find_first_not_of(" \t"))
        return {};
    PinName n;
    n.pin = after(words(line.substr(0, ports), "{}["), {"PACKAGE_PIN", "LOC"});
    // [get_ports {led[0]}]: the last bracket belongs to the command.
    std::string s = line.substr(ports + 9, std::min(line.find(';', ports), line.rfind(']') + 1) - ports - 9);
    if (!s.empty() && s.back() == ']')
        s.pop_back();
    std::erase(s, '\\'); // escaped brackets
    const std::vector<std::string> w = words(s, "{}");
    if (w.size() == 1 && w[0][0] != '-')
        n.signal = w[0];
    return n;
}

} // namespace

std::vector<PinName> parsePinNames(const std::string &text, PinFileType type)
{
    std::vector<PinName> out;
    const auto add = [&](PinName n) {
        if (!n.pin.empty() && !n.signal.empty())
            out.push_back(std::move(n));
    };
    std::string statement;
    for (size_t i = 0; i < text.size();) {
        const size_t e = std::min(text.find('\n', i), text.size());
        std::string line = text.substr(i, e - i);
        i = e + 1;
        while (!line.empty() && isSpace(line.back()))
            line.pop_back();
        if (type == PinFileType::Ucf) { // statements end with a semicolon
            line.resize(std::min(line.find('#'), line.size()));
            for (char c : line + "\n")
                if (c == ';') {
                    add(fromUcf(statement));
                    statement.clear();
                } else {
                    statement += c;
                }
            continue;
        }
        if (!line.empty() && line.back() == '\\') {
            line.back() = ' ';
            statement += line;
            continue;
        }
        statement += line;
        add(type == PinFileType::Qsf ? fromQsf(statement) : fromXdc(statement));
        statement.clear();
    }
    return out;
}

std::string normalPin(std::string pin)
{
    pin = upper(std::move(pin));
    if (pin.rfind("PIN_", 0) == 0)
        pin.erase(0, 4);
    if (pin.size() > 1 && pin[0] == 'P'
        && std::all_of(pin.begin() + 1, pin.end(), [](char c) { return c >= '0' && c <= '9'; }))
        pin.erase(0, 1);
    return pin;
}

} // namespace properprobe
