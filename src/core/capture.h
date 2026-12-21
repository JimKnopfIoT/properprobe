// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "pins.h"

#include <iosfwd>

namespace properprobe {

// Value of one waveform. Gap: nothing known (chain lost or recording paused).
enum class Level : uint8_t { Low, High, Z, Weak0, Weak1, Pull0, Pull1, Keeper, Gap };

Level toLevel(Drive d);
const char *toString(Level l);
// Weak and pulled levels count like driven ones.
inline bool isHigh(Level l) { return l == Level::High || l == Level::Weak1 || l == Level::Pull1; }
inline bool isLow(Level l) { return l == Level::Low || l == Level::Weak0 || l == Level::Pull0; }

struct Change {
    double time; // seconds
    Level level;
};

struct Track {
    std::string scope, name; // for the VCD export
    std::vector<Change> changes;
    uint64_t transitions = 0; // without changes from or to Gap
};

// Stores only changes, so quiet signals cost nothing.
class Capture {
public:
    static constexpr size_t MaxChanges = 16'000'000; // about 256 MB

    int addTrack(std::string scope, std::string name);
    void renameTrack(int track, std::string name) { tracks_.at(size_t(track)).name = std::move(name); }
    void resetTransitions(int track) { tracks_.at(size_t(track)).transitions = 0; }
    void removeTracks();
    void clear(); // drops the data, keeps the tracks
    // Times must not decrease.
    void set(int track, double time, Level level);
    void gap(double time);
    void extend(double time);
    // Forgets everything before that time.
    void trim(double time);

    const std::vector<Track> &tracks() const { return tracks_; }
    double begin() const { return begin_; }
    double end() const { return end_; }
    bool empty() const { return begin_ < 0; }
    bool full() const { return total_ >= MaxChanges; }
    // Index of the change valid at that time, -1 before the first one.
    long find(int track, double time) const;
    Level at(int track, double time) const;
    void writeVcd(std::ostream &out) const;

private:
    std::vector<Track> tracks_;
    double begin_ = -1, end_ = 0;
    size_t total_ = 0;
};

} // namespace properprobe
