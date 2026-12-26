// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ftdi_adapter.h"

#include "husky.h"

#include <ftdi.h>
#include <libusb.h>

#include <algorithm>
#include <chrono>
#include <thread>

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

// ChipWhisperer: libftdi cannot open it, as it refuses to set a baud rate and
// has other endpoints.
class ImitationIo : public ByteIo {
public:
    ImitationIo(const FtdiProfile &p, const std::string &serial)
    {
        if (libusb_init(&usb_) < 0)
            throw TransportError("libusb could not be initialised");
        try {
            open(p, serial);
        } catch (...) {
            close();
            throw;
        }
    }
    ~ImitationIo() override { close(); }
    ImitationIo(const ImitationIo &) = delete;
    ImitationIo &operator=(const ImitationIo &) = delete;

    void write(const Bytes &d) override
    {
        for (size_t at = 0; at < d.size();) {
            const int n = int(std::min(d.size() - at, Packet)); // the size of its buffer
            int done = 0;
            const int r = libusb_bulk_transfer(dev_, out_, const_cast<uint8_t *>(d.data()) + at, n, &done, 1000);
            if (r < 0 || done != n)
                fail(r, "write");
            at += size_t(n);
        }
    }
    Bytes read(size_t n) override
    {
        Bytes b;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (b.size() < n) {
            uint8_t packet[512];
            int got = 0;
            const int r = libusb_bulk_transfer(dev_, in_, packet, sizeof packet, &got, 1000);
            if (r < 0)
                fail(r, "read");
            if (got > 2) // two status bytes first
                b.insert(b.end(), packet + 2, packet + got);
            else if (std::chrono::steady_clock::now() > deadline)
                throw TransportError("adapter does not answer");
        }
        if (b.size() != n)
            throw TransportError("adapter returned too many bytes");
        return b;
    }

private:
    static constexpr size_t Packet = 64;
    static constexpr int Interface = 1;

    [[noreturn]] static void fail(int r, const std::string &what)
    {
        if (r == LIBUSB_ERROR_TIMEOUT)
            throw TransportError("adapter does not answer");
        throw TransportError("cannot " + what + ": " + (r < 0 ? libusb_strerror(libusb_error(r)) : "incomplete"));
    }
    // Opens the first fitting device; an error of libusb if there is none.
    int find(const FtdiProfile &p, const std::string &serial)
    {
        libusb_device **list = nullptr;
        const ssize_t n = libusb_get_device_list(usb_, &list);
        int error = LIBUSB_ERROR_NO_DEVICE;
        for (ssize_t i = 0; i < n && !dev_; ++i) {
            libusb_device_descriptor d;
            if (libusb_get_device_descriptor(list[i], &d) < 0 || d.idVendor != p.vid || d.idProduct != p.pid)
                continue;
            if ((error = libusb_open(list[i], &dev_)) < 0) {
                dev_ = nullptr;
                continue;
            }
            unsigned char text[128] = "";
            libusb_get_string_descriptor_ascii(dev_, d.iSerialNumber, text, sizeof text);
            if (!serial.empty() && serial != reinterpret_cast<const char *>(text)) {
                forget();
                error = LIBUSB_ERROR_NO_DEVICE;
            }
        }
        if (n >= 0)
            libusb_free_device_list(list, 1);
        return dev_ ? 0 : error;
    }
    void forget()
    {
        if (dev_)
            libusb_close(dev_);
        dev_ = nullptr;
    }
    bool mpsseOn()
    {
        unsigned char on = 0;
        return libusb_control_transfer(dev_, 0xc1, 0x22, 0x42, 0, &on, 1, 1000) == 1 && on == 1 && findEndpoints();
    }
    void open(const FtdiProfile &p, const std::string &serial)
    {
        if (const int r = find(p, serial); r < 0)
            fail(r, std::string("open ") + p.name);
        if (!mpsseOn()) {
            switchHuskyToJtag(dev_);
            forget();
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
            for (;;) { // it comes back as a new device, and needs its access rights first
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                if (find(p, serial) == 0 && mpsseOn())
                    break;
                forget();
                if (std::chrono::steady_clock::now() > deadline)
                    throw TransportError("the Husky did not come back in JTAG mode");
            }
        }
        libusb_set_auto_detach_kernel_driver(dev_, 1);
        if (const int r = libusb_claim_interface(dev_, Interface); r < 0)
            fail(r, "claim the interface");
        claimed_ = true;
        // SIO_RESET, the only one of FTDI's requests that does something here.
        if (const int r = libusb_control_transfer(dev_, 0x40, 0, 0, Interface, nullptr, 0, 1000); r < 0)
            fail(r, "reset");
    }
    bool findEndpoints()
    {
        libusb_config_descriptor *c = nullptr;
        if (libusb_get_active_config_descriptor(libusb_get_device(dev_), &c) < 0)
            return false;
        if (c->bNumInterfaces > Interface && c->interface[Interface].num_altsetting > 0) {
            const auto &i = c->interface[Interface].altsetting[0];
            for (int k = 0; k < i.bNumEndpoints; ++k)
                if ((i.endpoint[k].bmAttributes & 3) == LIBUSB_TRANSFER_TYPE_BULK)
                    (i.endpoint[k].bEndpointAddress & 0x80 ? in_ : out_) = i.endpoint[k].bEndpointAddress;
        }
        libusb_free_config_descriptor(c);
        return in_ && out_;
    }
    void close()
    {
        if (claimed_)
            libusb_release_interface(dev_, Interface);
        if (dev_)
            libusb_close(dev_);
        libusb_exit(usb_);
    }
    libusb_context *usb_ = nullptr;
    libusb_device_handle *dev_ = nullptr;
    bool claimed_ = false;
    uint8_t in_ = 0, out_ = 0;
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
        {"husky", "ChipWhisperer Husky", 0x2b3e, 0xace5, 1, 0x001b, 0x001b, true},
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
    MpsseConfig cfg;
    cfg.gpioValue = p.gpioValue;
    cfg.gpioDirection = p.gpioDirection;
    if (p.imitation) {
        cfg.imitation = true;
        cfg.maxResponse = 62; // a packet without its two status bytes
        return std::make_unique<MpsseTransport>(std::make_unique<ImitationIo>(p, serial), cfg);
    }
    auto io = std::make_unique<FtdiIo>(p, serial);
    cfg.highSpeed = io->highSpeed();
    cfg.maxResponse = cfg.highSpeed ? 2048 : 256;
    cfg.exchange = cfg.highSpeed; // the older chips have too small buffers
    return std::make_unique<MpsseTransport>(std::move(io), cfg);
}

} // namespace properprobe
