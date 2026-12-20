// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "trace.h"

#include <algorithm>

namespace properprobe {

void Trace::add(TraceEntry e)
{
    const std::lock_guard lk(m_);
    e.last = e.time;
    recent_.push_back(e);
    if (recent_.size() > MaxRecent)
        recent_.pop_front();
    if (!entries_.empty()) {
        TraceEntry &b = entries_.back();
        if (b.kind == e.kind && b.tdi == e.tdi) {
            b.last = e.time;
            b.tdo = std::move(e.tdo);
            ++b.count;
            return;
        }
    }
    entries_.push_back(std::move(e));
    if (entries_.size() > MaxEntries)
        entries_.pop_front();
}

void Trace::clear()
{
    const std::lock_guard lk(m_);
    entries_.clear();
    recent_.clear();
}

std::vector<TraceEntry> Trace::recent() const
{
    const std::lock_guard lk(m_);
    return {recent_.begin(), recent_.end()};
}

std::vector<TraceEntry> Trace::entries() const
{
    const std::lock_guard lk(m_);
    return {entries_.begin(), entries_.end()};
}

void TracingTransport::clock(const Bits &tms, const Bits &tdi, Bits *tdo)
{
    const double time = now_();
    Bits own;
    Bits &out = tdo ? *tdo : own;
    t_->clock(tms, tdi, &out);
    // Of a long burst only the end is kept: noting thousands of equal scans
    // would take longer than the pause between two bursts may last.
    const size_t from = tms.size() > LongBurst ? tms.size() - BurstTail : 0;
    for (size_t i = 0; i < tms.size(); ++i) {
        if (i < from) {
            ones_ = tms[i] ? ones_ + 1 : 0;
            state_ = ones_ >= 5 ? TapState::Reset : nextState(state_, tms[i]);
            whole_ = false;
            continue;
        }
        if (state_ == TapState::ShiftDr || state_ == TapState::ShiftIr) {
            in_.push_back(tdi[i]);
            out_.push_back(i < out.size() ? out[i] : 0);
        }
        // Five ones lead to Reset from everywhere, also if the state was unknown.
        ones_ = tms[i] ? ones_ + 1 : 0;
        const TapState next = ones_ >= 5 ? TapState::Reset : nextState(state_, tms[i]);
        if (next == TapState::Reset && (state_ != TapState::Reset || ones_ == 5)) {
            trace_.add({TraceEntry::Reset, time, time, 1, {}, {}});
            in_.clear();
            out_.clear();
        } else if (next == TapState::UpdateDr || next == TapState::UpdateIr) {
            if (!in_.empty() && whole_)
                trace_.add({next == TapState::UpdateIr ? TraceEntry::Ir : TraceEntry::Dr, time, time, 1, in_, out_});
            in_.clear();
            out_.clear();
            whole_ = true;
        }
        state_ = next;
    }
}

std::string toHex(const Bits &bits)
{
    std::string s;
    for (size_t i = 0; i < bits.size(); i += 4) {
        int digit = 0;
        for (size_t k = i; k < std::min(i + 4, bits.size()); ++k)
            digit |= (bits[k] ? 1 : 0) << (k - i);
        s += "0123456789ABCDEF"[digit];
    }
    std::reverse(s.begin(), s.end());
    return s;
}

std::vector<std::string> instructionNames(const Bits &ir, const std::vector<Device> &devices)
{
    size_t sum = 0;
    for (const Device &d : devices) {
        if (d.irLength <= 0)
            return {};
        sum += size_t(d.irLength);
    }
    if (sum != ir.size())
        return {};
    std::vector<std::string> names;
    auto at = ir.begin();
    for (const Device &d : devices) {
        const Bits part(at, at + d.irLength);
        at += d.irLength;
        std::string name = "?";
        if (std::all_of(part.begin(), part.end(), [](auto b) { return b == 1; })) {
            name = "BYPASS"; // all ones by the standard
        } else if (d.bsdl) {
            for (const auto &[n, codes] : d.bsdl->opcodes)
                for (const std::string &c : codes)
                    if (name == "?" && matchesPattern(part, c))
                        name = n;
            if (matchesPattern(part, d.bsdl->sampleOpcode()))
                name = "SAMPLE";
        }
        names.push_back(name);
    }
    return names;
}

} // namespace properprobe
