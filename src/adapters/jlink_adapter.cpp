// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "jlink_adapter.h"

#include <libjaylink/libjaylink.h>

#include <algorithm>
#include <cmath>

namespace properprobe {
namespace {

constexpr size_t MaxBits = 2048 * 8; // fits into the buffer of all models

void check(int r, const std::string &what)
{
    if (r != JAYLINK_OK)
        throw TransportError("cannot " + what + ": " + jaylink_strerror(r));
}

struct ContextExit {
    void operator()(jaylink_context *c) const { jaylink_exit(c); }
};
using Context = std::unique_ptr<jaylink_context, ContextExit>;

Context newContext()
{
    jaylink_context *c = nullptr;
    check(jaylink_init(&c), "initialise libjaylink");
    return Context(c);
}

class DeviceList {
public:
    explicit DeviceList(jaylink_context *c)
    {
        check(jaylink_discovery_scan(c, JAYLINK_HIF_USB), "search for J-Links");
        check(jaylink_get_devices(c, &devs_, &count_), "list J-Links");
    }
    ~DeviceList() { jaylink_free_devices(devs_, true); }
    DeviceList(const DeviceList &) = delete;
    DeviceList &operator=(const DeviceList &) = delete;
    jaylink_device **begin() const { return devs_; }
    jaylink_device **end() const { return devs_ + count_; }

private:
    jaylink_device **devs_ = nullptr;
    size_t count_ = 0;
};

std::string serialOf(const jaylink_device *d)
{
    uint32_t n = 0;
    return jaylink_device_get_serial_number(d, &n) == JAYLINK_OK ? std::to_string(n) : std::string();
}

class JlinkTransport : public Transport {
public:
    JlinkTransport(const std::string &serial, double hz, double *actual) : c_(newContext())
    {
        const DeviceList list(c_.get());
        const auto it = std::find_if(list.begin(), list.end(),
                                     [&](auto *d) { return serial.empty() || serialOf(d) == serial; });
        if (it == list.end())
            throw TransportError("no such J-Link found");
        check(jaylink_open(*it, &h_), "open J-Link");
        try {
            setup(hz, actual);
        } catch (...) {
            jaylink_close(h_);
            throw;
        }
    }
    ~JlinkTransport() override { jaylink_close(h_); }
    JlinkTransport(const JlinkTransport &) = delete;
    JlinkTransport &operator=(const JlinkTransport &) = delete;

    void clock(const Bits &tms, const Bits &tdi, Bits *tdo) override
    {
        if (tms.size() != tdi.size())
            throw TransportError("TMS and TDI differ in length");
        if (tdo) {
            tdo->clear();
            tdo->reserve(tms.size());
        }
        for (size_t pos = 0; pos < tms.size(); pos += MaxBits) {
            const size_t n = std::min(MaxBits, tms.size() - pos);
            std::vector<uint8_t> m((n + 7) / 8), d(m.size()), in(m.size());
            for (size_t i = 0; i < n; ++i) {
                m[i / 8] = uint8_t(m[i / 8] | ((tms[pos + i] ? 1u : 0u) << (i % 8)));
                d[i / 8] = uint8_t(d[i / 8] | ((tdi[pos + i] ? 1u : 0u) << (i % 8)));
            }
            check(jaylink_jtag_io(h_, m.data(), d.data(), in.data(), uint16_t(n), version_), "transfer JTAG data");
            for (size_t i = 0; tdo && i < n; ++i)
                tdo->push_back((in[i / 8] >> (i % 8)) & 1);
        }
    }

    // Faster ones wait for USB in between.
    double burstSpeed() const override { return 1e6; }
    double setSpeed(double hz) override
    {
        double actual = 0;
        check(jaylink_set_speed(h_, jlinkSpeed(hz, speed_.freq, speed_.div, &actual)), "set the clock speed");
        return actual;
    }

private:
    void setup(double hz, double *actual)
    {
        uint8_t caps[JAYLINK_DEV_EXT_CAPS_SIZE] = {};
        check(jaylink_get_caps(h_, caps), "read the capabilities");
        if (jaylink_has_cap(caps, JAYLINK_DEV_CAP_GET_EXT_CAPS))
            check(jaylink_get_extended_caps(h_, caps), "read the capabilities");
        if (jaylink_has_cap(caps, JAYLINK_DEV_CAP_GET_HW_VERSION)) {
            jaylink_hardware_version v;
            check(jaylink_get_hardware_version(h_, &v), "read the hardware version");
            if (v.major >= 5)
                version_ = JAYLINK_JTAG_VERSION_3;
        }
        if (jaylink_has_cap(caps, JAYLINK_DEV_CAP_SELECT_TIF))
            check(jaylink_select_interface(h_, JAYLINK_TIF_JTAG, nullptr), "select JTAG");

        jaylink_hardware_status s;
        check(jaylink_get_hardware_status(h_, &s), "read the target voltage");
        if (s.target_voltage < 1000)
            throw TransportError("target has no supply voltage");

        if (jaylink_has_cap(caps, JAYLINK_DEV_CAP_GET_SPEEDS))
            check(jaylink_get_speeds(h_, &speed_), "read the clock speeds");
        const double set = setSpeed(hz);
        if (actual)
            *actual = set;
        check(jaylink_jtag_set_trst(h_), "release TRST");
    }

    Context c_;
    jaylink_device_handle *h_ = nullptr;
    jaylink_speed speed_{12000000, 1}; // oldest models
    jaylink_jtag_version version_ = JAYLINK_JTAG_VERSION_2;
};

} // namespace

uint16_t jlinkSpeed(double hz, uint32_t freq, uint16_t minDivider, double *actual)
{
    if (!(hz >= 1000))
        throw TransportError("TCK frequency must be at least 1 kHz");
    const double div = std::max({std::ceil(freq / hz - 1e-9), double(minDivider), 1.0});
    // 0xffff would mean adaptive clocking.
    const double khz = std::clamp(std::floor(freq / div / 1000), 1.0, 65534.0);
    if (actual)
        *actual = khz * 1000;
    return uint16_t(khz);
}

std::vector<std::string> listJlinks()
{
    const Context c = newContext();
    const DeviceList list(c.get());
    std::vector<std::string> out;
    for (const auto *d : list)
        out.push_back(serialOf(d));
    return out;
}

std::unique_ptr<Transport> openJlink(const std::string &serial, double hz, double *actual)
{
    return std::make_unique<JlinkTransport>(serial, hz, actual);
}

} // namespace properprobe
