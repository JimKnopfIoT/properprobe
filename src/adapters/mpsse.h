// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "tap.h"

#include <memory>

namespace properprobe {

using Bytes = std::vector<uint8_t>;

// Byte stream to an FTDI chip in MPSSE mode. Both calls handle all bytes or
// throw TransportError.
class ByteIo {
public:
    virtual ~ByteIo() = default;
    virtual void write(const Bytes &data) = 0;
    virtual Bytes read(size_t n) = 0;
    // Writes and reads at the same time, so that the chip never has to wait.
    virtual Bytes exchange(const Bytes &data, size_t n)
    {
        write(data);
        return read(n);
    }
};

struct MpsseConfig {
    // Start state of the GPIO pins, low byte ADBUS, high byte ACBUS.
    uint16_t gpioValue = 0x0008;
    uint16_t gpioDirection = 0x000b; // 1 = output; only TCK, TDI and TMS
    bool highSpeed = false;          // FT2232H, FT4232H, FT232H: 60 MHz clock
    size_t maxResponse = 256;        // must fit into the chip's buffer
    bool exchange = false;           // ByteIo::exchange really overlaps
    // The ChipWhisperer only imitates the FTDI chip: it does not answer bad
    // commands, reads TDO wrongly if a TMS command has several clocks, has a
    // fixed clock, and stops until every packet has been fetched. A full packet
    // leaves by itself.
    bool imitation = false;
};

class MpsseTransport : public Transport {
public:
    MpsseTransport(std::unique_ptr<ByteIo> io, const MpsseConfig &cfg);
    // Sets the fastest TCK that does not exceed hz and returns it.
    double setFrequency(double hz);
    void clock(const Bits &tms, const Bits &tdi, Bits *tdo) override;
    double setSpeed(double hz) override { return setFrequency(hz); }
    double burstSpeed() const override { return cfg_.exchange ? 15e6 : 0; }
    double transferTime() const override { return transferTime_; }

private:
    struct Reply {
        size_t bits;
        bool packed; // whole bytes; otherwise the bits sit at the top of one byte
    };
    void flush(Bits *tdo);
    void synchronize();

    std::unique_ptr<ByteIo> io_;
    MpsseConfig cfg_;
    uint8_t heldTms_ = 1; // TMS level between commands
    Bytes out_;
    std::vector<Reply> replies_;
    size_t replyBytes_ = 0;
    double transferTime_ = 0;
};

} // namespace properprobe
