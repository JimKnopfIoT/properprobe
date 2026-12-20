// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "chain.h"

#include <deque>
#include <functional>
#include <mutex>

namespace properprobe {

// One operation on the JTAG chain. The first bit is the one shifted first.
struct TraceEntry {
    enum Kind { Reset, Ir, Dr } kind = Reset;
    double time = 0, last = 0; // seconds, of the first and the latest repetition
    uint64_t count = 1;        // equal operations in a row are one entry
    Bits tdi, tdo;             // tdo: of the latest one
};

// Keeps the latest operations. May be read from another thread.
class Trace {
public:
    static constexpr size_t MaxEntries = 300;
    static constexpr size_t MaxRecent = 60;
    void add(TraceEntry e);
    void clear();
    std::vector<TraceEntry> entries() const;
    // The latest operations one by one.
    std::vector<TraceEntry> recent() const;

private:
    mutable std::mutex m_;
    std::deque<TraceEntry> entries_, recent_;
};

// Passes everything on and reads the operations from TMS.
class TracingTransport : public Transport {
public:
    using Clock = std::function<double()>;
    TracingTransport(std::unique_ptr<Transport> t, Trace &trace, Clock now)
        : t_(std::move(t)), trace_(trace), now_(std::move(now)) {}
    void clock(const Bits &tms, const Bits &tdi, Bits *tdo) override;
    double setSpeed(double hz) override { return t_->setSpeed(hz); }
    double burstSpeed() const override { return t_->burstSpeed(); }
    double transferTime() const override { return t_->transferTime(); }

private:
    std::unique_ptr<Transport> t_;
    Trace &trace_;
    Clock now_;
    TapState state_ = TapState::Idle;
    int ones_ = 0;
    static constexpr size_t LongBurst = 50000, BurstTail = 5000; // clocks
    Bits in_, out_;
    bool whole_ = true; // in_ and out_ hold the scan from its start
};

// Last bit first, as registers are written.
std::string toHex(const Bits &bits);
// Instruction of every device, "?" if unknown; empty if the length does not fit.
std::vector<std::string> instructionNames(const Bits &ir, const std::vector<Device> &devices);

} // namespace properprobe
