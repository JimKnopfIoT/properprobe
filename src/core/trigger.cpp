// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "trigger.h"

namespace properprobe {

void Trigger::arm(std::vector<TriggerCondition> conditions)
{
    conditions_ = std::move(conditions);
    last_.clear();
}

bool Trigger::feed(const std::vector<Level> &levels)
{
    bool any = false, match = true, edges = false, edge = false;
    for (const TriggerCondition &c : conditions_) {
        if (c.kind == TriggerKind::None)
            continue;
        any = true;
        const Level now = levels.at(size_t(c.track));
        const Level before = last_.empty() ? Level::Gap : last_.at(size_t(c.track));
        const bool known = now != Level::Gap && before != Level::Gap;
        const bool rising = known && isHigh(now) && !isHigh(before), falling = known && isLow(now) && !isLow(before);
        switch (c.kind) {
        case TriggerKind::High: match = match && isHigh(now); break;
        case TriggerKind::Low: match = match && isLow(now); break;
        case TriggerKind::Rising: edges = true; edge = edge || rising; break;
        case TriggerKind::Falling: edges = true; edge = edge || falling; break;
        case TriggerKind::Edge: edges = true; edge = edge || rising || falling; break;
        case TriggerKind::None: break;
        }
    }
    last_ = levels;
    return any && match && (edge || !edges);
}

} // namespace properprobe
