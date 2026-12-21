// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "chain.h"

#include <algorithm>
#include <cstdio>

namespace properprobe {
namespace {

constexpr size_t MaxDevices = 64;
constexpr size_t MaxIrBits = 1024;

bool usable(const Device &d) { return d.bsdl && d.bsdl->boundaryLength > 0 && !d.bsdl->sampleOpcode().empty(); }
bool samplable(const Device &d) { return usable(d) && d.mode != Mode::Bypass; }
bool extest(const Device &d) { return usable(d) && d.mode == Mode::Extest; }

std::string hex(uint32_t v)
{
    char s[16];
    std::snprintf(s, sizeof s, "0x%08X", v);
    return s;
}

} // namespace

std::vector<std::optional<uint32_t>> Chain::readIds()
{
    tap_.reset();
    // After reset every device selects IDCODE (first bit 1) or BYPASS (one 0).
    // The ones we shift in mark the end of the chain.
    const Bits tdo = tap_.shiftDr(Bits((MaxDevices + 1) * 32, 1));
    if (std::all_of(tdo.begin(), tdo.end(), [](uint8_t b) { return b == 0; }))
        throw ChainError("TDO is always 0: target unpowered, or TDO not connected");
    if (std::all_of(tdo.begin(), tdo.end(), [](uint8_t b) { return b == 1; }))
        throw ChainError("TDO is always 1: no device answers");

    std::vector<std::optional<uint32_t>> ids;
    size_t i = 0;
    while (true) {
        if (ids.size() > MaxDevices)
            throw ChainError("no end of chain found, signals are probably unreliable");
        if (i >= tdo.size())
            throw ChainError("no end of chain found");
        if (!tdo[i]) {
            ids.push_back(std::nullopt);
            ++i;
            continue;
        }
        if (i + 32 > tdo.size())
            throw ChainError("no end of chain found");
        uint32_t id = 0;
        for (size_t k = 0; k < 32; ++k)
            id |= uint32_t(tdo[i + k]) << k;
        if (id == 0xFFFFFFFFu)
            break;
        ids.push_back(id);
        i += 32;
    }
    if (!std::all_of(tdo.begin() + long(i), tdo.end(), [](uint8_t b) { return b == 1; }))
        throw ChainError("unexpected data after the chain, signals are probably unreliable");
    return ids;
}

int Chain::measureIr()
{
    // One 0 travels through a register full of ones. Ones follow, so that all
    // devices end up in BYPASS; loading zeros could select EXTEST.
    Bits tdi(2 * MaxIrBits + 1, 1);
    tdi[MaxIrBits] = 0;
    const Bits tdo = tap_.shiftIr(tdi);
    for (size_t i = MaxIrBits; i < tdo.size(); ++i)
        if (!tdo[i])
            return int(i - MaxIrBits);
    throw ChainError("cannot measure the instruction register length");
}

void Chain::detect()
{
    armed_ = false;
    devices_.clear();
    totalIr_ = 0;
    const auto ids = readIds();
    const int ir = measureIr();
    if (ir < int(ids.size()) * 2)
        throw ChainError("instruction registers are too short for " + std::to_string(ids.size()) + " devices");
    for (const auto &id : ids)
        devices_.push_back({id, 0, nullptr, Mode::Sample, {}});
    totalIr_ = ir;
    resolveIrLengths();
}

void Chain::resolveIrLengths()
{
    int known = 0;
    Device *unknown = nullptr;
    int count = 0;
    for (Device &d : devices_) {
        if (d.irLength) {
            known += d.irLength;
        } else {
            unknown = &d;
            ++count;
        }
    }
    if (count == 1 && totalIr_ - known >= 2)
        unknown->irLength = totalIr_ - known;
}

void Chain::assign(size_t device, std::shared_ptr<const Bsdl> bsdl)
{
    Device &d = devices_.at(device);
    if (bsdl == d.bsdl)
        return;
    if (extest(d))
        tap_.reset(); // the new file may have other cells
    d.mode = Mode::Sample;
    d.drive.clear();
    if (bsdl)
        d.irLength = bsdl->irLength;
    else if (d.bsdl)
        d.irLength = 0; // came from the file that goes away
    d.bsdl = std::move(bsdl);
    armed_ = false;
    resolveIrLengths();
}

void Chain::setIrLength(size_t device, int length)
{
    Device &d = devices_.at(device);
    if (d.bsdl && d.bsdl->irLength != length)
        throw ChainError("the BSDL file defines a different IR length");
    d.irLength = length;
    armed_ = false;
    resolveIrLengths();
}

void Chain::setMode(size_t device, Mode mode)
{
    Device &d = devices_.at(device);
    if (mode == d.mode)
        return;
    if (mode == Mode::Extest) {
        if (!usable(d) || d.bsdl->opcode("EXTEST").empty())
            throw ChainError("device " + std::to_string(device) + " has no EXTEST");
        if (d.drive.size() != d.bsdl->cells.size())
            throw ChainError("no data to drive the pins of device " + std::to_string(device));
    }
    const bool wasDriving = extest(d);
    d.mode = mode;
    if (wasDriving)
        tap_.reset();
    armed_ = false;
}

void Chain::setDrive(size_t device, Bits bits)
{
    Device &d = devices_.at(device);
    if (!d.bsdl || bits.size() != d.bsdl->cells.size())
        throw ChainError("drive data of device " + std::to_string(device) + " has the wrong length");
    d.drive = std::move(bits);
}

bool Chain::driving() const
{
    return std::any_of(devices_.begin(), devices_.end(), extest);
}

void Chain::release()
{
    tap_.reset();
    for (Device &d : devices_)
        if (d.mode == Mode::Extest)
            d.mode = Mode::Sample;
    armed_ = false;
}

Bits Chain::scanData() const
{
    Bits tdi;
    for (const Device &d : devices_) {
        if (extest(d))
            tdi.insert(tdi.end(), d.drive.begin(), d.drive.end());
        else if (samplable(d))
            for (const Cell &c : d.bsdl->cells) // preload safe values
                tdi.push_back(c.safe == '1');
        else
            tdi.push_back(0);
    }
    return tdi;
}

void Chain::arm()
{
    armed_ = false;
    std::vector<bool> chosen;
    for (const Device &d : devices_)
        chosen.push_back(samplable(d));
    loadSample(chosen);
    if (driving()) {
        // SAMPLE/PRELOAD puts the data into the update latches first, so the
        // pins take exactly these values the moment EXTEST is loaded.
        tap_.shiftDr(scanData());
        Bits ir;
        for (const Device &d : devices_) {
            const std::string op = extest(d) ? d.bsdl->opcode("EXTEST") : samplable(d) ? d.bsdl->sampleOpcode() : "";
            const Bits b = op.empty() ? Bits(size_t(d.irLength), 1) : bitsFromMsbString(op);
            ir.insert(ir.end(), b.begin(), b.end());
        }
        tap_.shiftIr(ir);
    }
    armed_ = true;
}

std::optional<int> Chain::measureBoundary(size_t device, int longest)
{
    if (driving())
        throw ChainError("pins are driven");
    armed_ = false;
    std::vector<bool> chosen(devices_.size(), false);
    chosen.at(device) = samplable(devices_.at(device));
    loadSample(chosen);
    // The others add one BYPASS bit each.
    const size_t others = devices_.size() - 1;
    const Bits mark = bitsFromU32(Sentinel);
    Bits tdi = mark;
    tdi.resize(mark.size() + others + size_t(longest), 1);
    const Bits tdo = tap_.shiftDr(tdi);
    tap_.reset();
    for (size_t n = 1; n <= size_t(longest); ++n)
        if (std::equal(mark.begin(), mark.end(), tdo.begin() + long(others + n)))
            return int(n);
    return std::nullopt;
}

void Chain::loadSample(const std::vector<bool> &chosen)
{
    if (devices_.empty())
        throw ChainError("no chain detected");
    int sum = 0;
    Bits ir;
    bool any = false;
    for (size_t i = 0; i < devices_.size(); ++i) {
        const Device &d = devices_[i];
        if (!d.irLength)
            throw ChainError("IR length of device " + std::to_string(i) + " is unknown, assign a BSDL file");
        sum += d.irLength;
        if (chosen[i]) {
            const Bits op = bitsFromMsbString(d.bsdl->sampleOpcode());
            ir.insert(ir.end(), op.begin(), op.end());
            any = true;
        } else {
            ir.insert(ir.end(), size_t(d.irLength), 1); // BYPASS
        }
    }
    if (sum != totalIr_)
        throw ChainError("IR lengths add up to " + std::to_string(sum) + " bits, but the chain has "
                         + std::to_string(totalIr_) + ": wrong BSDL file?");
    if (!any)
        throw ChainError("no device with a usable BSDL file");

    // Some chips (STM32F1) capture the instruction loaded last instead of the
    // fixed pattern; only right after a reset both agree.
    tap_.reset();
    const Bits captured = tap_.shiftIr(ir);
    size_t pos = 0;
    for (size_t i = 0; i < devices_.size(); ++i) {
        const Device &d = devices_[i];
        const Bits part(captured.begin() + long(pos), captured.begin() + long(pos) + d.irLength);
        pos += size_t(d.irLength);
        const bool ok = d.bsdl && !d.bsdl->irCapture.empty() ? matchesPattern(part, d.bsdl->irCapture)
                                                              : part[0] == 1 && part[1] == 0;
        if (!ok)
            throw ChainError("device " + std::to_string(i) + " answers with an unexpected IR value");
    }
}

Burst Chain::burst(size_t device, int cell, int clocks)
{
    if (driving())
        throw ChainError("pins are driven");
    if (!samplable(devices_.at(device)))
        throw ChainError("no device with a usable BSDL file");
    if (!armed_)
        arm();
    const size_t at = position(device, cell);
    Burst b;
    b.clocksPerSample = int(at) + 1 + Tap::ExtraClocks;
    for (const Bits &scan : tap_.repeatDr(at + 1, size_t(std::max(1, clocks / b.clocksPerSample))))
        b.levels.push_back(scan[at]);
    return b;
}

size_t Chain::position(size_t device, int cell) const
{
    size_t at = size_t(cell);
    for (size_t i = 0; i < device; ++i)
        at += samplable(devices_[i]) ? size_t(devices_[i].bsdl->boundaryLength) : 1;
    return at;
}

Bursts Chain::bursts(const std::vector<size_t> &positions, int clocks)
{
    if (driving())
        throw ChainError("pins are driven");
    if (!armed_)
        arm();
    const size_t length = *std::max_element(positions.begin(), positions.end()) + 1;
    const int perSample = int(length) + Tap::ExtraClocks;
    const auto scan = [&](int c) { return tap_.repeatDr(length, size_t(std::max(1, c / perSample))); };
    if (startTime_ < 0) {
        double time[2] = {1e9, 1e9};
        for (int round = 0; round < 6; ++round)
            for (int i : {0, 1}) {
                scan(i ? clocks : clocks / 2);
                time[i] = std::min(time[i], tap_.transferTime());
            }
        startTime_ = std::max(0.0, 2 * time[0] - time[1]);
    }
    const auto scans = scan(clocks);
    Bursts b;
    const double t = tap_.transferTime();
    b.step = t > 0 ? (t - startTime_) / double(scans.size()) : perSample / hz_;
    b.levels.resize(positions.size());
    for (size_t p = 0; p < positions.size(); ++p) {
        b.levels[p].reserve(scans.size());
        for (const Bits &s : scans)
            b.levels[p].push_back(s[positions[p]]);
    }
    return b;
}

double Chain::findBurstSpeed()
{
    if (driving())
        return 0;
    const double fastest = tap_.burstSpeed();
    for (double hz = fastest; hz > 0 && hz >= std::min(fastest, 1e6); hz /= 2.5) {
        const double set = setSpeed(hz);
        bool good = set > 0;
        try {
            for (int i = 0; good && i < 50; ++i)
                good = sample().status == SampleStatus::Ok;
        } catch (const ChainError &) {
            good = false; // too fast for the wiring
        }
        if (good)
            return set;
    }
    return 0;
}

double Chain::burstStep(size_t device, int cell, int clocks, double hz)
{
    // The difference of two lengths leaves out the time for starting a transfer.
    double time[2] = {1e9, 1e9};
    size_t samples[2] = {};
    for (int round = 0; round < 6; ++round)
        for (int i : {0, 1}) {
            const Burst b = burst(device, cell, i ? clocks : clocks / 2);
            samples[i] = b.levels.size();
            const double t = tap_.transferTime();
            if (t <= 0 || samples[1] == samples[0])
                return b.clocksPerSample / hz;
            time[i] = std::min(time[i], t);
        }
    return (time[1] - time[0]) / double(samples[1] - samples[0]);
}

Sample Chain::sample()
{
    Sample r;
    try {
        if (!armed_) {
            // Check that the same devices are back before trusting any data.
            const auto ids = readIds();
            if (ids.size() != devices_.size())
                throw ChainError("chain changed: " + std::to_string(ids.size()) + " devices instead of "
                                 + std::to_string(devices_.size()));
            for (size_t i = 0; i < ids.size(); ++i)
                if (ids[i] != devices_[i].idcode)
                    throw ChainError("device " + std::to_string(i) + " changed, IDCODE is now "
                                     + (ids[i] ? hex(*ids[i]) : std::string("missing")));
            arm();
        }

        const Bits mark = bitsFromU32(Sentinel);
        Bits tdi = mark;
        const Bits data = scanData();
        tdi.insert(tdi.end(), data.begin(), data.end());
        const size_t len = data.size();
        const Bits tdo = tap_.shiftDr(tdi);
        if (!std::equal(mark.begin(), mark.end(), tdo.begin() + long(len))) {
            armed_ = false;
            const auto ids = readIds(); // throws if the chain is gone
            if (ids.size() != devices_.size())
                throw ChainError("chain changed");
            arm();
            r.status = SampleStatus::Rearmed;
            r.message = "a device reset its TAP, SAMPLE was loaded again";
            return r;
        }
        size_t pos = 0;
        for (const Device &d : devices_) {
            const size_t n = samplable(d) ? size_t(d.bsdl->boundaryLength) : 1;
            r.boundary.push_back(samplable(d) ? Bits(tdo.begin() + long(pos), tdo.begin() + long(pos + n)) : Bits{});
            pos += n;
        }
        r.status = SampleStatus::Ok;
    } catch (const ChainError &e) {
        armed_ = false;
        r.boundary.clear();
        r.status = SampleStatus::Lost;
        r.message = e.what();
    }
    return r;
}

} // namespace properprobe
