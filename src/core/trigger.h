// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "capture.h"

namespace properprobe {

enum class TriggerKind : uint8_t { None, Rising, Falling, Edge, High, Low };

struct TriggerCondition {
    int track;
    TriggerKind kind;
};

// Fires when all levels match and, if edges are given, at least one of them
// happens in the same sample. Unknown values never match, so the end of a gap
// is not an edge. Weak and pulled levels count like driven ones.
class Trigger {
public:
    void arm(std::vector<TriggerCondition> conditions);
    // Takes the levels of all tracks, indexed by track number.
    bool feed(const std::vector<Level> &levels);
    void gap() { last_.clear(); }

private:
    std::vector<TriggerCondition> conditions_;
    std::vector<Level> last_;
};

} // namespace properprobe
