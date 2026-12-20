// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ftdi_adapter.h"

#include <ftdi.h>
#include <libusb.h>

#include <chrono>

namespace properprobe {
namespace {

struct FtdiFree {
    void operator()(ftdi_context *c) const { ftdi_free(c); }
};
using Context = std::unique_ptr<ftdi_context, FtdiFree>;

Context newContext()
{
    Context c(ftdi_new());
    if (!c)
        throw TransportError("libftdi could not be initialised");
    return c;
}

class FtdiIo : public ByteIo {
public:
    FtdiIo(const FtdiProfile &p, const std::string &serial) : c_(newContext())
    {
        // Give the port back to the kernel's serial driver when closing.
        c_->module_detach_mode = AUTO_DETACH_REATACH_SIO_MODULE;
        check(ftdi_set_interface(c_.get(), p.channel ? INTERFACE_B : INTERFACE_A), "select channel");
        check(ftdi_usb_open_desc(c_.get(), p.vid, p.pid, nullptr, serial.empty() ? nullptr : serial.c_str()),
              std::string("open ") + p.name);
        open_ = true;
        try {
            c_->usb_read_timeout = c_->usb_write_timeout = 1000;
            check(ftdi_usb_reset(c_.get()), "reset");
            check(ftdi_set_latency_timer(c_.get(), 1), "set latency");
            check(ftdi_set_bitmode(c_.get(), 0, BITMODE_RESET), "reset mode");
            check(ftdi_set_bitmode(c_.get(), 0, BITMODE_MPSSE), "enable MPSSE");
            check(ftdi_tcioflush(c_.get()), "clear buffers");
            ftdi_write_data_set_chunksize(c_.get(), 65536);
            ftdi_read_data_set_chunksize(c_.get(), 16384);
        } catch (...) {
            close();
            throw;
        }
    }
    ~FtdiIo() override { close(); }
    FtdiIo(const FtdiIo &) = delete;
    FtdiIo &operator=(const FtdiIo &) = delete;

    bool highSpeed() const { return c_->type == TYPE_2232H || c_->type == TYPE_4232H || c_->type == TYPE_232H; }

    void write(const Bytes &d) override
    {
        const int n = ftdi_write_data(c_.get(), d.data(), int(d.size()));
        check(n, "write");
        if (size_t(n) != d.size())
            throw TransportError("adapter accepted only part of the data");
    }
    Bytes read(size_t n) override
    {
        using Clock = std::chrono::steady_clock;
        Bytes b(n);
        size_t got = 0;
        const auto deadline = Clock::now() + std::chrono::seconds(1);
        while (got < n) {
            const int r = ftdi_read_data(c_.get(), b.data() + got, int(n - got));
            check(r, "read");
            got += size_t(r);
            if (got < n && Clock::now() > deadline)
                throw TransportError("adapter does not answer");
        }
        return b;
    }

    Bytes exchange(const Bytes &d, size_t n) override
    {
        Bytes out = d, in(n);
        ftdi_transfer_control *r = ftdi_read_data_submit(c_.get(), in.data(), int(n));
        if (!r)
            check(-1, "start reading");
        ftdi_transfer_control *w = ftdi_write_data_submit(c_.get(), out.data(), int(out.size()));
        const bool ok = w && finish(w, int(out.size())) & finish(r, int(n));
        if (!w)
            cancel(r);
        if (!ok)
            throw TransportError("adapter does not answer");
        return in;
    }

private:
    static void cancel(ftdi_transfer_control *t)
    {
        timeval limit{1, 0};
        ftdi_transfer_data_cancel(t, &limit); // also frees it
    }
    // Waits at most a second; the buffers stay in use until then.
    bool finish(ftdi_transfer_control *t, int n)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (!t->completed && std::chrono::steady_clock::now() < deadline) {
            timeval tv{0, 100000};
            if (libusb_handle_events_timeout_completed(c_->usb_ctx, &tv, &t->completed) < 0)
                break;
        }
        if (!t->completed) {
            cancel(t);
            return false;
        }
        return ftdi_transfer_data_done(t) == n;
    }
    void check(int r, const std::string &what)
    {
        if (r < 0)
            throw TransportError("cannot " + what + ": " + ftdi_get_error_string(c_.get()));
    }
    void close()
    {
        if (!open_)
            return;
        ftdi_set_bitmode(c_.get(), 0, BITMODE_RESET); // all pins become inputs
        ftdi_usb_close(c_.get());
        open_ = false;
    }
    Context c_;
    bool open_ = false;
};

} // namespace

const std::vector<FtdiProfile> &ftdiProfiles()
{
    // GPIO states as in OpenOCD's layout_init.
    static const std::vector<FtdiProfile> p{
        {"olimex-tiny-h", "Olimex ARM-USB-TINY-H", 0x15ba, 0x002a, 0, 0x0808, 0x0a1b},
        {"olimex-tiny", "Olimex ARM-USB-TINY", 0x15ba, 0x0004, 0, 0x0808, 0x0a1b},
        {"olimex-ocd-h", "Olimex ARM-USB-OCD-H", 0x15ba, 0x002b, 0, 0x0908, 0x0b1b},
        {"olimex-ocd", "Olimex ARM-USB-OCD", 0x15ba, 0x0003, 0, 0x0c08, 0x0f1b},
        {"tumpa", "TIAO TUMPA", 0x0403, 0x8a98, 0, 0x0038, 0x087b},
        {"husky", "ChipWhisperer Husky (MPSSE mode)", 0x2b3e, 0xace5, 1, 0x001b, 0x001b},
        {"ft2232", "FT2232D/H, channel A", 0x0403, 0x6010, 0, 0x0008, 0x000b},
        {"ft2232-b", "FT2232D/H, channel B", 0x0403, 0x6010, 1, 0x0008, 0x000b},
    };
    return p;
}

const FtdiProfile *findFtdiProfile(const std::string &id)
{
    for (const auto &p : ftdiProfiles())
        if (id == p.id)
            return &p;
    return nullptr;
}

std::vector<FtdiDeviceInfo> listFtdiAdapters()
{
    std::vector<FtdiDeviceInfo> out;
    const Context c = newContext();
    for (const auto &p : ftdiProfiles()) {
        ftdi_device_list *list = nullptr;
        if (ftdi_usb_find_all(c.get(), &list, p.vid, p.pid) < 0)
            throw TransportError(std::string("cannot list USB devices: ") + ftdi_get_error_string(c.get()));
        for (auto *d = list; d; d = d->next) {
            char desc[128] = "", serial[128] = "";
            if (ftdi_usb_get_strings2(c.get(), d->dev, nullptr, 0, desc, sizeof desc, serial, sizeof serial) < 0)
                desc[0] = serial[0] = 0; // e.g. no permission or no serial number
            out.push_back({&p, desc, serial});
        }
        ftdi_list_free(&list);
    }
    return out;
}

std::unique_ptr<MpsseTransport> openFtdi(const FtdiProfile &p, const std::string &serial)
{
    auto io = std::make_unique<FtdiIo>(p, serial);
    MpsseConfig cfg;
    cfg.gpioValue = p.gpioValue;
    cfg.gpioDirection = p.gpioDirection;
    cfg.highSpeed = io->highSpeed();
    cfg.maxResponse = cfg.highSpeed ? 2048 : 256;
    cfg.exchange = cfg.highSpeed; // the older chips have too small buffers
    return std::make_unique<MpsseTransport>(std::move(io), cfg);
}

} // namespace properprobe
