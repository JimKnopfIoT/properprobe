// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mpsse.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace properprobe {
namespace {

// FTDI AN_108. Data leaves on the falling and is sampled on the rising edge.
constexpr uint8_t BytesOut = 0x19, BytesInOut = 0x39;
constexpr uint8_t BitsOut = 0x1b, BitsInOut = 0x3b;
constexpr uint8_t TmsOut = 0x4b, TmsInOut = 0x6b;
constexpr uint8_t SetLow = 0x80, SetHigh = 0x82, LoopbackOff = 0x85, SetDivisor = 0x86, SendNow = 0x87;
constexpr uint8_t Divide5Off = 0x8a, ThreePhaseOff = 0x8d, AdaptiveOff = 0x97;
constexpr uint8_t ReadLow = 0x81;
constexpr uint8_t BadCommand = 0xaa, BadCommandReply = 0xfa;

constexpr uint16_t PinTck = 0x01, PinTdi = 0x02, PinTdo = 0x04, PinTms = 0x08;
constexpr size_t MaxOut = 4096;
constexpr double ImitationHz = 500e3; // about, according to its manual

} // namespace

MpsseTransport::MpsseTransport(std::unique_ptr<ByteIo> io, const MpsseConfig &cfg) : io_(std::move(io)), cfg_(cfg)
{
    synchronize();
    // The clock commands need TCK to idle low. TMS high keeps the TAPs in reset.
    const uint16_t value = uint16_t((cfg_.gpioValue & ~PinTck) | PinTms);
    const uint16_t dir = uint16_t((cfg_.gpioDirection | PinTck | PinTdi | PinTms) & ~PinTdo);
    Bytes init;
    if (cfg_.highSpeed)
        init = {Divide5Off, AdaptiveOff, ThreePhaseOff};
    init.insert(init.end(), {LoopbackOff, SetLow, uint8_t(value), uint8_t(dir), SetHigh, uint8_t(value >> 8),
                             uint8_t(dir >> 8)});
    io_->write(init);
    setFrequency(1e6);
}

void MpsseTransport::synchronize()
{
    if (cfg_.imitation) {
        io_->write({ReadLow});
        if (io_->read(1) != Bytes{0}) // it never tells the real levels
            throw TransportError("adapter does not answer like a ChipWhisperer in MPSSE mode");
        return;
    }
    // An invalid command must be answered with its echo.
    io_->write({BadCommand, SendNow});
    const Bytes r = io_->read(2);
    if (r != Bytes{BadCommandReply, BadCommand})
        throw TransportError("adapter does not answer like an FTDI chip in MPSSE mode");
}

double MpsseTransport::setFrequency(double hz)
{
    if (!(hz > 0))
        throw TransportError("TCK frequency must be positive");
    if (cfg_.imitation)
        return ImitationHz;
    const double half = (cfg_.highSpeed ? 60e6 : 12e6) / 2;
    // The small margin keeps exact dividers from being rounded up.
    const double div = std::clamp(std::ceil(half / hz - 1e-9) - 1, 0.0, 65535.0);
    const auto d = uint16_t(div);
    io_->write({SetDivisor, uint8_t(d), uint8_t(d >> 8)});
    return half / (div + 1);
}

void MpsseTransport::clock(const Bits &tms, const Bits &tdi, Bits *tdo)
{
    if (tms.size() != tdi.size())
        throw TransportError("TMS and TDI differ in length");
    out_.clear();
    replies_.clear();
    replyBytes_ = 0;
    if (tdo) {
        tdo->clear();
        tdo->reserve(tms.size());
    }

    const size_t n = tms.size();
    const size_t maxResponse = cfg_.exchange ? n : cfg_.maxResponse;
    size_t i = 0;
    while (i < n) {
        if (tdo && replyBytes_ >= maxResponse)
            flush(tdo);
        else if (out_.size() >= MaxOut && !(tdo && cfg_.exchange))
            flush(tdo);

        size_t run = 0; // clocks for which TMS stays as it is
        while (i + run < n && (tms[i + run] != 0) == (heldTms_ != 0))
            ++run;
        if (run >= 8) {
            size_t bytes = std::min(run / 8, MaxOut);
            if (tdo)
                bytes = std::min(bytes, maxResponse - replyBytes_);
            out_.insert(out_.end(), {tdo ? BytesInOut : BytesOut, uint8_t(bytes - 1), uint8_t((bytes - 1) >> 8)});
            for (size_t b = 0; b < bytes; ++b) {
                uint8_t v = 0;
                for (size_t k = 0; k < 8; ++k)
                    v = uint8_t(v | (tdi[i++] ? 1u << k : 0u));
                out_.push_back(v);
            }
            if (tdo) {
                replies_.push_back({bytes * 8, true});
                replyBytes_ += bytes;
            }
        } else if (run > 0) {
            uint8_t v = 0;
            for (size_t k = 0; k < run; ++k)
                v = uint8_t(v | (tdi[i++] ? 1u << k : 0u));
            out_.insert(out_.end(), {tdo ? BitsInOut : BitsOut, uint8_t(run - 1), v});
            if (tdo) {
                replies_.push_back({run, false});
                ++replyBytes_;
            }
        } else {
            // TMS changes: TDI is constant in bit 7. The command allows 7 clocks,
            // but then bit 7 appears on TMS afterwards (seen on an FT2232H).
            const bool data = tdi[i] != 0;
            uint8_t v = data ? 0x80 : 0;
            size_t len = 0;
            const size_t most = tdo && cfg_.imitation ? 1 : 6;
            while (len < most && i < n && (tdi[i] != 0) == data) {
                heldTms_ = tms[i] ? 1 : 0;
                v = uint8_t(v | (heldTms_ << len));
                ++len;
                ++i;
            }
            for (size_t k = len; k < 7; ++k) // unused bits repeat the last level
                v = uint8_t(v | (heldTms_ << k));
            out_.insert(out_.end(), {tdo ? TmsInOut : TmsOut, uint8_t(len - 1), v});
            if (tdo) {
                replies_.push_back({len, false});
                ++replyBytes_;
            }
        }
    }
    flush(tdo);
}

void MpsseTransport::flush(Bits *tdo)
{
    if (out_.empty())
        return;
    if (replyBytes_ && !(cfg_.imitation && replyBytes_ == cfg_.maxResponse))
        out_.push_back(SendNow);
    const bool large = replyBytes_ && (out_.size() > MaxOut + 1 || replyBytes_ > cfg_.maxResponse);
    Bytes in;
    transferTime_ = 0;
    if (large && cfg_.exchange) {
        const auto start = std::chrono::steady_clock::now();
        in = io_->exchange(out_, replyBytes_);
        transferTime_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    } else
        io_->write(out_);
    out_.clear();
    if (!replyBytes_)
        return;
    if (!large || !cfg_.exchange)
        in = io_->read(replyBytes_);
    if (in.size() != replyBytes_)
        throw TransportError("adapter returned too few bytes");
    size_t p = 0;
    for (const Reply &r : replies_) {
        if (r.packed) {
            for (size_t k = 0; k < r.bits; ++k)
                tdo->push_back((in[p + k / 8] >> (k % 8)) & 1);
            p += r.bits / 8;
        } else {
            for (size_t k = 0; k < r.bits; ++k)
                tdo->push_back((in[p] >> (8 - r.bits + k)) & 1);
            ++p;
        }
    }
    replies_.clear();
    replyBytes_ = 0;
}

} // namespace properprobe
