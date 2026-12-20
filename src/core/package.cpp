// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "package.h"

#include "pinnames.h"

#include <algorithm>

namespace properprobe {
namespace {

struct Parts {
    std::string letters;
    int number = 0; // 0: not a pin number
};

Parts split(const std::string &pin)
{
    Parts p;
    size_t i = 0;
    while (i < pin.size() && pin[i] >= 'A' && pin[i] <= 'Z')
        ++i;
    p.letters = pin.substr(0, i);
    if (i == pin.size() || pin.size() - i > 4 || p.letters.size() > 2
        || !std::all_of(pin.begin() + long(i), pin.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return p;
    p.number = std::stoi(pin.substr(i));
    return p;
}

PackageShape guess(const std::vector<Parts> &pins, const std::string &name, int highest)
{
    const auto balls = std::count_if(pins.begin(), pins.end(), [](const Parts &p) { return p.number && !p.letters.empty(); });
    if (balls * 2 > long(pins.size()))
        return PackageShape::Grid;
    const auto has = [&](std::initializer_list<const char *> words) {
        return std::any_of(words.begin(), words.end(), [&](const char *w) { return name.find(w) != std::string::npos; });
    };
    if (has({"PLCC"}))
        return PackageShape::Plcc;
    if (has({"QF", "LCC"}))
        return PackageShape::Quad;
    if (has({"SO", "DIP"})) // also TSOP and SSOP
        return PackageShape::Dual;
    return highest <= 20 ? PackageShape::Dual : PackageShape::Quad;
}

} // namespace

PackageLayout layoutPackage(const std::vector<std::string> &names, const std::string &package, PackageShape wanted)
{
    PackageLayout l;
    l.places.resize(names.size());
    std::vector<Parts> pins;
    const bool onlyP = std::all_of(names.begin(), names.end(), [](const std::string &n) { return split(n).letters == "P"; });
    int highest = 0;
    for (const std::string &n : names) {
        pins.push_back(split(onlyP ? normalPin(n) : n)); // P1, P2, ... are no balls
        highest = std::max(highest, pins.back().number);
    }
    if (!highest)
        return l;
    l.shape = wanted == PackageShape::Auto ? guess(pins, package, highest) : wanted;

    if (l.shape == PackageShape::Grid) {
        for (const Parts &p : pins)
            if (p.number)
                l.rows.push_back(p.letters);
        // A to Y, then AA to AY
        std::sort(l.rows.begin(), l.rows.end(), [](const std::string &a, const std::string &b) {
            return a.size() != b.size() ? a.size() < b.size() : a < b;
        });
        l.rows.erase(std::unique(l.rows.begin(), l.rows.end()), l.rows.end());
        l.perSide = highest;
        for (size_t i = 0; i < pins.size(); ++i)
            if (pins[i].number)
                l.places[i] = {PackagePlace::Ball, pins[i].number - 1,
                               int(std::find(l.rows.begin(), l.rows.end(), pins[i].letters) - l.rows.begin())};
        return l;
    }

    const int sides = l.shape == PackageShape::Dual ? 2 : 4;
    // One number too many is the pad under the chip.
    const bool pad = highest > sides && highest % sides == 1;
    l.perSide = (highest - pad + sides - 1) / sides;
    const int n = l.perSide, shift = l.shape == PackageShape::Plcc ? (n + 1) / 2 : 0;
    for (size_t i = 0; i < pins.size(); ++i) {
        if (!pins[i].number || !pins[i].letters.empty())
            continue;
        if (pad && pins[i].number == highest) {
            l.places[i] = {PackagePlace::Center, 0, 0};
            continue;
        }
        // Counter-clockwise, starting at the top of the left side
        const int k = (pins[i].number - 1 - shift + sides * n) % (sides * n), at = k % n;
        if (sides == 2)
            l.places[i] = k < n ? PackagePlace{PackagePlace::Left, at, 0} : PackagePlace{PackagePlace::Right, n - 1 - at, 0};
        else
            switch (k / n) {
            case 0: l.places[i] = {PackagePlace::Left, at, 0}; break;
            case 1: l.places[i] = {PackagePlace::Bottom, at, 0}; break;
            case 2: l.places[i] = {PackagePlace::Right, n - 1 - at, 0}; break;
            default: l.places[i] = {PackagePlace::Top, n - 1 - at, 0}; break;
            }
    }
    return l;
}

} // namespace properprobe
