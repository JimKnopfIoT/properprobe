// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "husky.h"

#include "tap.h"

#include <libusb.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>

namespace properprobe {
namespace {

using Bytes = std::vector<uint8_t>;

std::mutex foldersLock;
std::vector<std::string> huskyFolders;

// Older ones have other registers: the wrong pins could be driven.
constexpr char OldestDate[] = "2026/09/25";

void pause(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

struct BitFile {
    std::string design, part, date, data;
};

// The fields of a .bit file: a letter, a length and the content.
BitFile parse(const std::string &s)
{
    const auto bad = [] { return TransportError("the FPGA file for the Husky is damaged"); };
    const auto number = [&](size_t at, size_t bytes) {
        if (at + bytes > s.size())
            throw bad();
        size_t v = 0;
        for (size_t i = 0; i < bytes; ++i)
            v = v << 8 | uint8_t(s[at + i]);
        return v;
    };
    BitFile f;
    size_t at = 2 + number(0, 2);
    if (number(at, 2) != 1)
        throw bad();
    at += 2;
    for (;;) {
        if (at >= s.size())
            throw bad();
        const char key = s[at++];
        const size_t bytes = key == 'e' ? 4 : 2, n = number(at, bytes);
        at += bytes;
        if (n > s.size() - at)
            throw bad();
        std::string value = s.substr(at, n);
        at += n;
        if (key == 'e') {
            f.data = std::move(value);
            return f;
        }
        value = value.c_str(); // without the zero at the end
        if (key == 'a')
            f.design = value;
        else if (key == 'b')
            f.part = value;
        else if (key == 'c')
            f.date = value;
    }
}

std::string contents(const std::string &file, size_t most)
{
    std::ifstream in(file, std::ios::binary);
    std::string s(most, '\0');
    in.read(s.data(), std::streamsize(most));
    s.resize(size_t(std::max<std::streamsize>(in.gcount(), 0)));
    return s;
}

constexpr size_t MostBytes = 8 << 20;

class Fpga {
public:
    explicit Fpga(libusb_device_handle *dev) : dev_(dev)
    {
        check(libusb_claim_interface(dev_, 0), "claim the Husky");
        libusb_config_descriptor *c = nullptr;
        if (libusb_get_active_config_descriptor(libusb_get_device(dev_), &c) == 0) {
            const auto &i = c->interface[0].altsetting[0];
            for (int k = 0; k < i.bNumEndpoints; ++k)
                if ((i.endpoint[k].bmAttributes & 3) == LIBUSB_TRANSFER_TYPE_BULK && !(i.endpoint[k].bEndpointAddress & 0x80))
                    out_ = i.endpoint[k].bEndpointAddress;
            libusb_free_config_descriptor(c);
        }
    }
    ~Fpga() { libusb_release_interface(dev_, 0); }
    Fpga(const Fpga &) = delete;
    Fpga &operator=(const Fpga &) = delete;

    bool load(const std::string &data, uint32_t hz)
    {
        if (!out_)
            throw TransportError("cannot load the FPGA of the Husky: no endpoint");
        send(0x16, 0xa0, {uint8_t(hz), uint8_t(hz >> 8), uint8_t(hz >> 16), uint8_t(hz >> 24)}); // erase
        pause(2);
        send(0x16, 0xa1);
        pause(2);
        std::string d = data + std::string(32, '\xff'); // some more clocks to finish
        for (size_t at = 0; at < d.size();) {
            const int n = int(std::min<size_t>(d.size() - at, 16384));
            int done = 0;
            check(libusb_bulk_transfer(dev_, out_, reinterpret_cast<uint8_t *>(d.data()) + at, n, &done, 5000), "load the FPGA of the Husky");
            if (done != n)
                throw TransportError("cannot load the FPGA of the Husky: incomplete");
            at += size_t(n);
        }
        bool ready = false;
        for (int i = 0; i < 50 && !ready; ++i) {
            uint8_t status[4] = {};
            check(libusb_control_transfer(dev_, 0xc1, 0x15, 0, 0, status, sizeof status, 1000), "read the state of the Husky");
            ready = status[0] & 1;
            if (!ready)
                pause(10);
        }
        send(0x16, 0xa2);
        return ready;
    }

    // Changes some bits of one byte of a register and looks whether it worked.
    void change(uint32_t address, size_t length, size_t index, uint8_t clear, uint8_t set)
    {
        Bytes b = read(address, length);
        b[index] = uint8_t((b[index] & ~clear) | set);
        Bytes d = header(address, length);
        d.insert(d.end(), b.begin(), b.end());
        send(0x13, 0, d);
        if (((read(address, length)[index] ^ set) & (clear | set)) != 0)
            throw TransportError("the FPGA of the Husky does not take the settings");
    }

    void send(uint8_t request, uint16_t value, Bytes d = {})
    {
        check(libusb_control_transfer(dev_, 0x41, request, value, 0, d.data(), uint16_t(d.size()), 1000), "set up the Husky");
    }

private:
    static Bytes header(uint32_t address, size_t length)
    {
        Bytes b;
        for (const uint32_t v : {uint32_t(length), address})
            for (int i = 0; i < 4; ++i)
                b.push_back(uint8_t(v >> (8 * i)));
        return b;
    }
    Bytes read(uint32_t address, size_t length)
    {
        send(0x12, 0, header(address, length));
        Bytes b(length);
        const int r = libusb_control_transfer(dev_, 0xc1, 0x12, 0, 0, b.data(), uint16_t(length), 1000);
        check(r, "read the settings of the Husky");
        if (size_t(r) != length)
            throw TransportError("cannot read the settings of the Husky: incomplete");
        return b;
    }
    static void check(int r, const std::string &what)
    {
        if (r < 0)
            throw TransportError("cannot " + what + ": " + libusb_strerror(libusb_error(r)));
    }
    libusb_device_handle *dev_;
    uint8_t out_ = 0;
};

} // namespace

void setHuskyFolders(std::vector<std::string> folders)
{
    const std::lock_guard<std::mutex> l(foldersLock);
    huskyFolders = std::move(folders);
}

std::string huskyBitstream(const std::string &file)
{
    BitFile f = parse(contents(file, MostBytes));
    if (f.design.rfind("cwhusky_top", 0) != 0 || f.part.rfind("7a35t", 0) != 0)
        throw TransportError("the FPGA file is not for a ChipWhisperer Husky");
    if (f.date < OldestDate)
        throw TransportError("the FPGA file for the Husky is too old");
    return std::move(f.data);
}

std::string findHuskyBitstream(const std::vector<std::string> &folders)
{
    namespace fs = std::filesystem;
    std::string best, date;
    for (const std::string &folder : folders) {
        std::error_code e;
        fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, e), end;
        for (int n = 0; !e && it != end && n < 20000; it.increment(e), ++n) {
            std::error_code ignored;
            if (it->path().extension() != ".bit" || !it->is_regular_file(ignored) || it->file_size(ignored) > MostBytes)
                continue;
            try {
                const std::string path = it->path().string();
                huskyBitstream(path);
                const std::string d = parse(contents(path, MostBytes)).date;
                if (d > date) {
                    best = path;
                    date = d;
                }
            } catch (const TransportError &) { // for another device
            }
        }
    }
    return best;
}

void switchHuskyToJtag(libusb_device_handle *dev)
{
    std::vector<std::string> folders;
    {
        const std::lock_guard<std::mutex> l(foldersLock);
        folders = huskyFolders;
    }
    const std::string file = findHuskyBitstream(folders);
    if (file.empty())
        throw TransportError("no FPGA file for the Husky found, copy bitstream.bit of the ChipWhisperer software 7");
    const std::string data = huskyBitstream(file);
    Fpga fpga(dev);
    // Always load it: whatever ran before may have left other settings.
    if (!fpga.load(data, 10000000) && !fpga.load(data, 1000000))
        throw TransportError("the FPGA of the Husky does not start");
    fpga.change(55, 8, 5, 0, 0x01);    // CW_IOROUTE_ADDR: the processor drives the lines
    fpga.change(57, 7, 2, 0x07, 0x02); // USERIO_CONFIG: JTAG on D3 and D5 to D7
    fpga.send(0x22, 0x0143);           // the direction of TMS follows this header
    // It leaves the USB before it could confirm this, so an error means nothing.
    libusb_control_transfer(dev, 0x41, 0x22, 0x42, 0, nullptr, 0, 1000);
}

} // namespace properprobe
