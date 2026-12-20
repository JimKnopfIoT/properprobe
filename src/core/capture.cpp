// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "capture.h"

#include <algorithm>
#include <cmath>
#include <ostream>

namespace properprobe {

Level toLevel(Drive d)
{
    switch (d) {
    case Drive::None: return Level::Gap;
    case Drive::Low: return Level::Low;
    case Drive::High: return Level::High;
    case Drive::Z: return Level::Z;
    case Drive::Weak0: return Level::Weak0;
    case Drive::Weak1: return Level::Weak1;
    case Drive::Pull0: return Level::Pull0;
    case Drive::Pull1: return Level::Pull1;
    case Drive::Keeper: return Level::Keeper;
    }
    return Level::Gap;
}

const char *toString(Level l)
{
    static const char *const n[] = {"0", "1", "Z", "WEAK0", "WEAK1", "PULL0", "PULL1", "KEEPER", "–"};
    return n[size_t(l)];
}

int Capture::addTrack(std::string scope, std::string name)
{
    tracks_.push_back({std::move(scope), std::move(name), {}, 0});
    return int(tracks_.size()) - 1;
}

void Capture::removeTracks()
{
    clear();
    tracks_.clear();
}

void Capture::clear()
{
    for (Track &t : tracks_) {
        t.changes.clear();
        t.transitions = 0;
    }
    begin_ = -1;
    end_ = 0;
    total_ = 0;
}

void Capture::extend(double time)
{
    if (begin_ < 0)
        begin_ = time;
    end_ = std::max(end_, time);
}

void Capture::set(int track, double time, Level level)
{
    extend(time);
    Track &t = tracks_.at(size_t(track));
    if (!t.changes.empty()) {
        const Level last = t.changes.back().level;
        if (last == level)
            return;
        if (last != Level::Gap && level != Level::Gap)
            ++t.transitions;
    }
    t.changes.push_back({time, level});
    ++total_;
}

void Capture::gap(double time)
{
    for (size_t i = 0; i < tracks_.size(); ++i)
        if (!tracks_[i].changes.empty())
            set(int(i), time, Level::Gap);
}

void Capture::trim(double time)
{
    time = std::min(time, end_);
    if (begin_ < 0 || time <= begin_)
        return;
    for (size_t i = 0; i < tracks_.size(); ++i) {
        const long first = find(int(i), time);
        if (first < 0)
            continue;
        auto &c = tracks_[i].changes;
        c.erase(c.begin(), c.begin() + first);
        c.front().time = time; // this value was valid before already
        total_ -= size_t(first);
    }
    begin_ = time;
}

long Capture::find(int track, double time) const
{
    const auto &c = tracks_.at(size_t(track)).changes;
    const auto it = std::upper_bound(c.begin(), c.end(), time, [](double v, const Change &x) { return v < x.time; });
    return long(it - c.begin()) - 1;
}

Level Capture::at(int track, double time) const
{
    const long i = find(track, time);
    return i < 0 || time > end_ ? Level::Gap : tracks_[size_t(track)].changes[size_t(i)].level;
}

void Capture::writeVcd(std::ostream &out) const
{
    const auto id = [](size_t n) { // printable characters ! to ~
        std::string s;
        do {
            s += char('!' + n % 94);
            n /= 94;
        } while (n);
        return s;
    };
    const auto value = [](Level l) {
        switch (l) {
        case Level::Low: case Level::Weak0: case Level::Pull0: return '0';
        case Level::High: case Level::Weak1: case Level::Pull1: return '1';
        case Level::Z: case Level::Keeper: return 'z';
        case Level::Gap: break;
        }
        return 'x';
    };
    const auto clean = [](std::string s) {
        for (char &c : s)
            c = c == '(' ? '[' : c == ')' ? ']' : (c > ' ' && c < 127) ? c : '_';
        return s.empty() ? std::string("_") : s;
    };

    out << "$timescale 1us $end\n";
    std::string scope;
    for (size_t i = 0; i < tracks_.size(); ++i) {
        const Track &t = tracks_[i];
        if (i == 0 || t.scope != scope) {
            if (i)
                out << "$upscope $end\n";
            scope = t.scope;
            out << "$scope module " << clean(scope) << " $end\n";
        }
        out << "$var wire 1 " << id(i) << ' ' << clean(t.name) << " $end\n";
    }
    if (!tracks_.empty())
        out << "$upscope $end\n";
    out << "$enddefinitions $end\n$dumpvars\n";
    for (size_t i = 0; i < tracks_.size(); ++i)
        out << 'x' << id(i) << '\n';
    out << "$end\n";

    struct Event {
        long long us;
        size_t track;
        Level level;
    };
    std::vector<Event> ev;
    ev.reserve(total_);
    for (size_t i = 0; i < tracks_.size(); ++i)
        for (const Change &c : tracks_[i].changes)
            ev.push_back({std::llround((c.time - begin_) * 1e6), i, c.level});
    std::stable_sort(ev.begin(), ev.end(), [](const Event &a, const Event &b) { return a.us < b.us; });
    long long now = -1;
    for (const Event &e : ev) {
        if (e.us != now)
            out << '#' << (now = e.us) << '\n';
        out << value(e.level) << id(e.track) << '\n';
    }
    if (!empty()) {
        const long long last = std::llround((end_ - begin_) * 1e6);
        if (last > now)
            out << '#' << last << '\n';
    }
}

} // namespace properprobe
