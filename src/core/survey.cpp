// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "survey.h"

#include <algorithm>

namespace properprobe {
namespace {

constexpr double Window = 0.016;                    // seconds
constexpr auto Pause = std::chrono::milliseconds(40); // leaves time for the recording
constexpr int MaxTries = 120, MaxWindows = 40;

} // namespace

void Survey::setPins(std::vector<Pin> pins, double hz)
{
    pins_ = std::move(pins);
    normalHz_ = hz;
    states_.clear();
    states_.resize(pins_.size());
    findings_.assign(pins_.size(), {});
    i2c_.clear();
}

void Survey::feed(const std::vector<Bits> &boundary)
{
    for (size_t i = 0; i < pins_.size(); ++i) {
        const Pin &p = pins_[i];
        if (p.device >= boundary.size() || size_t(p.cell) >= boundary[p.device].size())
            continue;
        State &s = states_[i];
        const uint8_t level = boundary[p.device][size_t(p.cell)];
        if (s.level && *s.level != level) {
            s.active = true;
            s.moved = Clock::now();
        }
        s.level = level;
    }
}

// Pins that moved just now come first: their traffic may soon be over.
int Survey::choose() const
{
    int best = -1;
    const auto rank = [&](const State &s) {
        return std::pair(Clock::now() - s.moved > std::chrono::milliseconds(500), s.tries);
    };
    for (size_t i = 0; i < states_.size(); ++i)
        if (states_[i].active && !states_[i].done && (best < 0 || rank(states_[i]) < rank(states_[size_t(best)])))
            best = int(i);
    return best;
}

bool Survey::set(size_t pin, Finding f)
{
    states_[pin].done = true;
    if (findings_[pin] == f)
        return false;
    findings_[pin] = f;
    return true;
}

bool Survey::step(Chain &chain)
{
    if (burstHz_ < 0 || Clock::now() < next_)
        return false;
    const int chosen = choose();
    if (chosen < 0)
        return false;
    if (burstHz_ == 0) {
        burstHz_ = chain.findBurstSpeed();
        if (burstHz_ <= 0) {
            burstHz_ = -1;
            chain.setSpeed(normalHz_);
            return false;
        }
    } else {
        chain.setSpeed(burstHz_);
    }

    // All moving pins nearer to TDO come along without extra time.
    const size_t pin = size_t(chosen);
    const size_t end = chain.position(pins_[pin].device, pins_[pin].cell);
    std::vector<size_t> members, positions;
    for (size_t i = 0; i < pins_.size(); ++i)
        if (const size_t at = chain.position(pins_[i].device, pins_[i].cell); states_[i].active && at <= end) {
            members.push_back(i);
            positions.push_back(at);
        }
    const Bursts b = chain.bursts(positions, int(burstHz_ * Window));
    chain.setSpeed(normalHz_);
    next_ = Clock::now() + Pause;

    const auto moves = [](const Bits &w) { return std::adjacent_find(w.begin(), w.end(), std::not_equal_to<>()) != w.end(); };
    size_t own = 0;
    while (members[own] != pin)
        ++own;
    State &s = states_[pin];
    ++s.tries;
    bool changed = false;
    if (moves(b.levels[own])) {
        for (size_t k = 0; k < members.size(); ++k) {
            if (k == own || !moves(b.levels[k]))
                continue;
            for (const bool ownIsClock : {true, false}) {
                const size_t c = ownIsClock ? own : k, d = ownIsClock ? k : own;
                I2cFinder &f = i2c_[{members[c], members[d]}];
                f.add(b.levels[c], b.levels[d]);
                if (f.found()) {
                    changed |= set(members[c], {Finding::I2cClock, 0, 0});
                    changed |= set(members[d], {Finding::I2cData, 0, 0});
                }
            }
        }
        s.line.add(b.levels[own], b.step);
        ++s.windows;
    }
    if (s.done)
        return changed;
    const bool last = s.tries >= MaxTries || s.windows >= MaxWindows;
    if (last || (s.windows >= 8 && s.windows % 4 == 0)) {
        const LineReport r = s.line.report();
        if (r.kind == LineReport::Uart)
            changed |= set(pin, {Finding::Uart, 0, r.baud});
        else if (r.kind == LineReport::Clock)
            changed |= set(pin, {Finding::Clock, r.frequency, 0});
        else if (r.kind == LineReport::TooFast && s.windows >= 16)
            changed |= set(pin, {Finding::Fast, 0, 0});
        else if (last)
            s.done = true;
    }
    return changed;
}

} // namespace properprobe
