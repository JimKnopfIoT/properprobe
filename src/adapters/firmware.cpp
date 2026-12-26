// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "firmware.h"

#include "bluetag.h"

#include "tap.h"

#include <libusb.h>
#include <sys/utsname.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <numeric>
#include <optional>
#include <thread>

namespace properprobe {
namespace {

using Clock = std::chrono::steady_clock;
using Kind = FirmwareError::Kind;

void sleep(int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); }

uint32_t word(const std::string &b, size_t at)
{
    uint32_t v = 0;
    for (size_t i = 0; i < 4; ++i)
        v |= uint32_t(uint8_t(b[at + i])) << (8 * i);
    return v;
}
std::string bytes(uint32_t v)
{
    std::string s;
    for (int i = 0; i < 4; ++i)
        s += char(v >> (8 * i));
    return s;
}

std::string printable(const std::string &b, size_t at, size_t most)
{
    std::string s;
    while (s.size() < most && at < b.size() && b[at] >= ' ' && b[at] < 127)
        s += b[at++];
    return s;
}

void report(const FirmwareProgress &p, FirmwareStep s, double x)
{
    if (p)
        p(s, x);
}

// ---- Propeller 1, the processor of the JTAGulator

constexpr size_t EepromSize = 32768;
const std::string JtagulatorName = "JTAGulator FW ";

std::vector<bool> lfsr(size_t n)
{
    std::vector<bool> out;
    for (uint8_t s = 'P'; out.size() < n;) {
        out.push_back(s & 1);
        s = uint8_t(s << 1 | ((s >> 7 ^ s >> 5 ^ s >> 4 ^ s >> 1) & 1));
    }
    return out;
}

// Three bits a character, as pulses that need no exact baud rate.
std::string pulses(uint32_t v)
{
    std::string s;
    for (int i = 0; i < 10; ++i, v >>= 3)
        s += char(0x92 | (v & 1) | (v & 2) << 2 | (v & 4) << 4);
    return s + char(0xf2 | (v & 1) | (v & 2) << 2);
}

void waitForPropeller(SerialLine &line, int seconds, const std::function<void(double)> &progress = {})
{
    const auto start = Clock::now();
    for (;;) {
        line.write("\xf9");
        if (const std::string r = line.read(20); !r.empty()) {
            if (r[0] & 1)
                throw FirmwareError(Kind::Verify, "the chip reports a checksum error");
            return;
        }
        const double t = std::chrono::duration<double>(Clock::now() - start).count();
        if (t > seconds)
            throw FirmwareError(Kind::Transfer, "the boot loader no longer answers");
        if (progress)
            progress(std::min(t / 5, 1.0));
    }
}

void loadPropeller(SerialLine &line, const std::string &image, bool eeprom, const FirmwareProgress &progress)
{
    line.restart(90); // the boot loader listens for a short time only
    const auto sequence = lfsr(500);
    std::string hello = "\xf9";
    for (size_t i = 0; i < 250; ++i)
        hello += char(sequence[i] ? 0xff : 0xfe);
    line.write(hello + std::string(258, '\xf9'));
    std::string answer;
    for (const auto end = Clock::now() + std::chrono::seconds(3); answer.size() < 258 && Clock::now() < end;)
        answer += line.read(100);
    bool good = answer.size() == 258;
    for (size_t i = 0; good && i < 250; ++i)
        good = bool(answer[i] & 1) == sequence[250 + i];
    int version = 0;
    for (size_t i = 0; good && i < 8; ++i)
        version |= (answer[250 + i] & 1) << i;
    if (!good || version != 1)
        throw FirmwareError(Kind::NoBootLoader, "no Propeller boot loader answers");

    const FirmwareStep step = eeprom ? FirmwareStep::Write : FirmwareStep::Trial;
    const double transfer = eeprom ? 0.6 : 0.8; // of this step
    line.write(pulses(eeprom ? 3 : 1) + pulses(uint32_t(image.size() / 4)));
    for (size_t at = 0; at < image.size(); at += 256) {
        std::string s;
        for (size_t i = at; i < at + 256; i += 4)
            s += pulses(word(image, i));
        line.write(s);
        report(progress, step, transfer * double(at) / double(image.size()));
    }
    line.drain();
    waitForPropeller(line, 10);
    if (!eeprom)
        return;
    waitForPropeller(line, 15, [&](double p) { report(progress, step, transfer + (1 - transfer) * p); });
    report(progress, FirmwareStep::Verify, 0);
    waitForPropeller(line, 10, [&](double p) { report(progress, FirmwareStep::Verify, p); });
}

// Without a restart, which would start the program in the EEPROM.
void checkAnswer(SerialLine &line, const std::string &version, Kind kind)
{
    std::string said;
    sleep(2000);
    for (const auto end = Clock::now() + std::chrono::seconds(8); Clock::now() < end;) {
        line.write("\r");
        said.clear();
        for (std::string s; !(s = line.read(300)).empty();)
            said += s;
        if (said.find('\0') != std::string::npos) // a mode for other programs, which outlasts a restart
            line.write("\x18");
        if (said.find("JTAG> ") != std::string::npos || said.find("GPIO> ") != std::string::npos)
            line.write("M\r"); // the menu it is in after that
        line.write("I\r");
        said.clear();
        for (std::string s; !(s = line.read(500)).empty();)
            said += s;
        const size_t at = said.find(JtagulatorName);
        if (at == std::string::npos)
            continue;
        if (printable(said, at + JtagulatorName.size(), 20) == version)
            return;
        break;
    }
    throw FirmwareError(kind, "the new firmware does not answer as expected");
}

// ---- SAM-BA, the boot loader in the ROM of the Husky's ATSAM3U

class Samba {
public:
    explicit Samba(SerialLine &line) : line_(line)
    {
        line_.write("N#"); // binary answers
        while (!line_.read(200).empty())
            ;
        try {
            id_ = read(0x400e0740) & 0x7fffffe0;
        } catch (const FirmwareError &e) {
            throw FirmwareError(Kind::NoBootLoader, e.what());
        }
        if (id_ == 0x28000960 || id_ == 0x28100960) // SAM3U4: two halves of 128 KiB
            flash_ = 0xe0000, halves_ = 2, stack_ = 0x20008000;
        else if (id_ == 0x280a0760 || id_ == 0x281a0760) // SAM3U2
            flash_ = 0x80000, halves_ = 1, stack_ = 0x20004000;
        else
            throw FirmwareError(Kind::WrongChip, "this chip is not the one of a Husky");
        for (int h = 0; h < halves_; ++h)
            write(Eefc + h * 0x200, 6 << 8); // wait states, needed for writing (errata)
        // Copies words. Flash can only be written in words, and the boot loader
        // reads it wrongly.
        static const uint16_t code[] = {0x4803, 0x4904, 0x4a04, // ldr r0 (to), r1 (from), r2 (count)
                                        0xc908, 0xc008,         // ldmia r1!, {r3}; stmia r0!, {r3}
                                        0x3a01, 0xd1fb, 0x4770}; // subs r2, #1; bne; bx lr
        std::string s;
        for (const uint16_t c : code)
            s += {char(c & 0xff), char(c >> 8)};
        s += bytes(0) + bytes(0) + bytes(Page / 4) + bytes(stack_) + bytes(Copier + 1);
        writeBlock(Copier, s);
    }
    static constexpr size_t Page = 256;

    void erase()
    {
        for (int h = 0; h < halves_; ++h) {
            command(h, 0x05, 0);
            ready(h, 10000);
        }
    }
    void writePage(size_t n, const std::string &data)
    {
        writeBlock(Buffer, data);
        copy(flash_ + uint32_t(n * Page), Buffer);
        command(0, 0x01, uint32_t(n));
        ready(0);
    }
    std::string readPage(size_t n)
    {
        copy(Buffer, flash_ + uint32_t(n * Page));
        // The boot loader cannot send powers of two above 32 bytes.
        send("o%08X,4#", Buffer);
        std::string s = answer(1);
        send("R%08X,%08X#", Buffer + 1, uint32_t(Page - 1));
        return s + answer(Page - 1);
    }
    void startFromFlash()
    {
        for (int i = 0; i < 10; ++i) {
            command(0, 0x0b, 1);
            ready(0);
            command(0, 0x0d, 0);
            ready(0);
            if (read(Eefc + 0x0c) & 2)
                return;
        }
        throw FirmwareError(Kind::Verify, "the chip cannot be told to start from its flash");
    }
    void reset()
    {
        write(0x400e1200, 0xa500000d);
        line_.drain();
    }

private:
    static constexpr uint32_t Eefc = 0x400e0800, Copier = 0x20001000, Buffer = 0x20001100;

    template <typename... A> void send(const char *format, A... a)
    {
        char s[32];
        std::snprintf(s, sizeof s, format, unsigned(a)...);
        line_.write(s);
    }
    std::string answer(size_t n)
    {
        std::string s;
        while (s.size() < n) {
            const std::string more = line_.read(1000);
            if (more.empty())
                throw FirmwareError(Kind::Transfer, "the boot loader does not answer");
            s += more;
        }
        if (s.size() != n)
            throw FirmwareError(Kind::Transfer, "the boot loader answers too much");
        return s;
    }
    uint32_t read(uint32_t at)
    {
        send("w%08X,4#", at);
        return word(answer(4), 0);
    }
    void write(uint32_t at, uint32_t v) { send("W%08X,%08X#", at, v); }
    void writeBlock(uint32_t at, const std::string &data)
    {
        send("S%08X,%08X#", at, uint32_t(data.size()));
        line_.drain(); // it gets confused if command and data share a packet
        line_.write(data);
        line_.drain();
    }
    void copy(uint32_t to, uint32_t from)
    {
        write(Copier + 0x10, to);
        write(Copier + 0x14, from);
        send("G%08X#", Copier + 0x1c); // stack pointer and start address
        line_.drain();
    }
    void command(int half, uint32_t c, uint32_t argument) { write(Eefc + uint32_t(half) * 0x200 + 4, 0x5a000000 | argument << 8 | c); }
    void ready(int half, int milliseconds = 5000)
    {
        for (const auto end = Clock::now() + std::chrono::milliseconds(milliseconds); Clock::now() < end; sleep(1)) {
            const uint32_t s = read(Eefc + uint32_t(half) * 0x200 + 8);
            if (s & 4)
                throw FirmwareError(Kind::Transfer, "the flash is locked");
            if (s & 1)
                return;
        }
        throw FirmwareError(Kind::Transfer, "the flash does not become ready");
    }
    SerialLine &line_;
    uint32_t id_ = 0, flash_ = 0, stack_ = 0;
    int halves_ = 1;
};

// ---- the Husky with its firmware running

constexpr uint16_t HuskyVid = 0x2b3e, HuskyPid = 0xace5;

class Usb {
public:
    Usb()
    {
        if (libusb_init(&c_) < 0)
            throw TransportError("libusb could not be initialised");
    }
    ~Usb() { libusb_exit(c_); }
    Usb(const Usb &) = delete;
    Usb &operator=(const Usb &) = delete;

    void huskys(const std::function<void(libusb_device_handle *, const std::string &serial)> &f) { devices(HuskyVid, HuskyPid, f); }
    void devices(uint16_t vid, uint16_t pid, const std::function<void(libusb_device_handle *, const std::string &serial)> &f)
    {
        libusb_device **list = nullptr;
        const ssize_t n = libusb_get_device_list(c_, &list);
        for (ssize_t i = 0; i < n; ++i) {
            libusb_device_descriptor d;
            if (libusb_get_device_descriptor(list[i], &d) < 0 || d.idVendor != vid || d.idProduct != pid)
                continue;
            libusb_device_handle *h = nullptr;
            unsigned char text[128] = "";
            if (libusb_open(list[i], &h) == 0)
                libusb_get_string_descriptor_ascii(h, d.iSerialNumber, text, sizeof text);
            try {
                f(h, reinterpret_cast<const char *>(text));
            } catch (...) {
                if (h)
                    libusb_close(h);
                libusb_free_device_list(list, 1);
                throw;
            }
            if (h)
                libusb_close(h);
        }
        if (n >= 0)
            libusb_free_device_list(list, 1);
    }

private:
    libusb_context *c_ = nullptr;
};

// ---- the boot loader in the ROM of the RP2040 (PICOBOOT)

constexpr uint16_t PicoVid = 0x2e8a, PicoPid = 0x0003;

class PicoUsb : public PicoFlash {
public:
    explicit PicoUsb(libusb_device_handle *h) : h_(h)
    {
        libusb_config_descriptor *c = nullptr;
        if (libusb_get_active_config_descriptor(libusb_get_device(h), &c) < 0)
            throw FirmwareError(Kind::NoBootLoader, "the boot loader cannot be used");
        for (int i = 0; i < c->bNumInterfaces; ++i) {
            const auto &d = c->interface[i].altsetting[0];
            if (d.bInterfaceClass != 0xff || d.bNumEndpoints != 2) // the other one is the drive
                continue;
            interface_ = d.bInterfaceNumber;
            for (int e = 0; e < 2; ++e) {
                const uint8_t a = d.endpoint[e].bEndpointAddress;
                (a & 0x80 ? in_ : out_) = a;
            }
        }
        libusb_free_config_descriptor(c);
        if (interface_ < 0 || !in_ || !out_ || libusb_claim_interface(h, interface_) < 0)
            throw FirmwareError(Kind::NoBootLoader, "the boot loader cannot be used");
        libusb_clear_halt(h, in_);
        libusb_clear_halt(h, out_);
        libusb_control_transfer(h, 0x41, 0x41, 0, uint16_t(interface_), nullptr, 0, 1000); // reset
        try {
            command(0x01, std::string(1, 1)); // nobody writes through the drive meanwhile
            command(0x06, {});                // flash ready for commands
        } catch (...) {
            libusb_release_interface(h_, interface_);
            throw;
        }
    }
    ~PicoUsb() override { libusb_release_interface(h_, interface_); }
    PicoUsb(const PicoUsb &) = delete;
    PicoUsb &operator=(const PicoUsb &) = delete;

    void erase(uint32_t at, uint32_t size) override { command(0x03, bytes(at) + bytes(size)); }
    void write(uint32_t at, const std::string &data) override { command(0x05, bytes(at) + bytes(uint32_t(data.size())), data); }
    std::string read(uint32_t at, uint32_t size) override { return command(0x84, bytes(at) + bytes(size), {}, size); }
    void restart() override { command(0x02, bytes(0) + bytes(0x20042000) + bytes(300)); }

private:
    void transfer(uint8_t endpoint, std::string &data)
    {
        int done = 0;
        const int e = libusb_bulk_transfer(h_, endpoint, reinterpret_cast<unsigned char *>(data.data()), int(data.size()), &done, 5000);
        if (e < 0 || done != int(data.size()))
            throw FirmwareError(Kind::Transfer, std::string("the boot loader does not answer, ") + libusb_error_name(e));
    }
    std::string command(uint8_t id, std::string arguments, std::string data = {}, uint32_t wanted = 0)
    {
        const bool reads = id & 0x80;
        std::string c = bytes(0x431fd10b) + bytes(++token_) + char(id) + char(arguments.size()) + std::string(2, '\0')
            + bytes(reads ? wanted : uint32_t(data.size()));
        arguments.resize(16);
        c += arguments;
        transfer(out_, c);
        if (reads)
            data.resize(wanted);
        if (!data.empty())
            transfer(reads ? in_ : out_, data);
        // An empty packet the other way ends it.
        unsigned char none[64];
        int done = 0;
        if (const int e = libusb_bulk_transfer(h_, reads ? out_ : in_, none, reads ? 0 : 1, &done, 10000); e < 0)
            throw FirmwareError(Kind::Transfer, std::string("the boot loader refuses, ") + libusb_error_name(e));
        return data;
    }
    libusb_device_handle *h_;
    int interface_ = -1;
    uint8_t in_ = 0, out_ = 0;
    uint32_t token_ = 0;
};

// UF2: blocks of 512 bytes that say where they belong. Empty if it is none.
std::string readUf2(const std::string &b)
{
    if (b.size() < 512 || word(b, 0) != 0x0a324655 || word(b, 4) != 0x9e5d5157)
        return {};
    const auto damaged = [] { return FirmwareError(Kind::Damaged, "the file is damaged or incomplete"); };
    const size_t blocks = b.size() / 512;
    if (b.size() % 512 || word(b, 24) != blocks)
        throw damaged();
    std::string out;
    for (size_t i = 0; i < blocks; ++i) {
        const size_t at = i * 512;
        if (word(b, at) != 0x0a324655 || word(b, at + 4) != 0x9e5d5157 || word(b, at + 508) != 0x0ab16f30 || word(b, at + 20) != i)
            throw damaged();
        if (!(word(b, at + 8) & 0x2000) || word(b, at + 28) != 0xe48bff56) // family RP2040
            throw FirmwareError(Kind::UnknownFile, "this firmware is not for an RP2040");
        const uint32_t to = word(b, at + 12) - PicoFlash::Start;
        if (word(b, at + 16) != PicoFlash::Page || to % PicoFlash::Page || to < out.size() || to >= 0x200000)
            throw damaged();
        out.resize(to, '\xff');
        out += b.substr(at + 32, PicoFlash::Page);
    }
    return out;
}

// Without this driver the erased Husky could not be written: look before erasing.
bool serialDriverThere()
{
    namespace fs = std::filesystem;
    std::error_code e;
    if (fs::exists("/sys/bus/usb/drivers/cdc_acm", e))
        return true;
    utsname u;
    if (::uname(&u) < 0)
        return false;
    const fs::path dir = fs::path("/lib/modules") / u.release / "kernel/drivers/usb/class";
    for (const char *end : {"", ".zst", ".xz", ".gz"})
        if (fs::exists(dir / (std::string("cdc-acm.ko") + end), e))
            return true;
    return false;
}

std::vector<std::string> sambaPorts()
{
    std::vector<std::string> out;
    for (const auto &p : listSerialPorts(SambaVid, SambaPid))
        out.push_back(p.path);
    return out;
}

} // namespace

FirmwareFile readFirmware(std::string b)
{
    if (const size_t at = b.find(JtagulatorName); at != std::string::npos) {
        // The boot loader wants the sum of all bytes to be 0.
        if (b.size() != EepromSize || std::accumulate(b.begin(), b.end(), uint8_t(0), [](uint8_t s, char c) { return uint8_t(s + uint8_t(c)); }))
            throw FirmwareError(Kind::Damaged, "the file is damaged or incomplete");
        const std::string v = printable(b, at + JtagulatorName.size(), 20);
        return {FirmwareDevice::Jtagulator, v, std::move(b)};
    }
    if (std::string flash = readUf2(b); !flash.empty()) {
        if (flash.find("Aodrulez/blueTag") == std::string::npos)
            throw FirmwareError(Kind::UnknownFile, "this is not blueTag");
        // The version is an ordinary text among others, only ours is unmistakable.
        std::string version;
        if (const size_t at = flash.find("+uart"); at != std::string::npos)
            version = printable(flash, flash.rfind('\0', at) + 1, 20);
        return {FirmwareDevice::Pico, version, std::move(flash)};
    }
    // Stack in RAM and start address in flash, then the USB ids of the device.
    if (b.size() < 1024 || b.find("NewAE") == std::string::npos || word(b, 0) >> 20 != 0x200 || word(b, 4) >> 20 != 0 || !(b[4] & 1))
        throw FirmwareError(Kind::UnknownFile, "this is not firmware for a JTAGulator, Husky or Pico");
    const uint32_t start = word(b, 4);
    if (b.find(std::string("\x3e\x2b\xe5\xac", 4)) == std::string::npos || b.find("ChipWhisperer Husky") == std::string::npos)
        throw FirmwareError(Kind::OtherChipWhisperer, "this firmware is for another ChipWhisperer");
    if (b.size() > 0x20000 || start < 0x80000 || start >= 0x80000 + b.size())
        throw FirmwareError(Kind::Damaged, "the file is damaged or incomplete");
    std::string day;
    static const char *const months[] = {"Jan ", "Feb ", "Mar ", "Apr ", "May ", "Jun ", "Jul ", "Aug ", "Sep ", "Oct ", "Nov ", "Dec "};
    for (const char *m : months) // from __DATE__, "Nov 18 2026"
        for (size_t at = b.find(m); at != std::string::npos && day.empty(); at = b.find(m, at + 1))
            if (const std::string s = printable(b, at, 11); s.size() == 11 && s[6] == ' ' && s[7] == '2' && s[8] == '0')
                day = s;
    return {FirmwareDevice::Husky, day, std::move(b)};
}

void updateJtagulator(SerialLine &line, const FirmwareFile &f, const FirmwareProgress &progress, bool trialOnly)
{
    if (f.device != FirmwareDevice::Jtagulator)
        throw FirmwareError(Kind::UnknownFile, "this firmware is for another device");
    try {
        loadPropeller(line, f.bytes, false, progress);
    } catch (const FirmwareError &e) {
        if (e.kind == Kind::NoBootLoader)
            throw;
        throw FirmwareError(Kind::TrialFailed, e.what());
    }
    checkAnswer(line, f.version, Kind::TrialFailed);
    report(progress, FirmwareStep::Trial, 1);
    if (trialOnly)
        return;
    loadPropeller(line, f.bytes, true, progress);
    report(progress, FirmwareStep::Restart, 0);
    line.restart(0); // now from the EEPROM
    checkAnswer(line, f.version, Kind::NotBack);
    report(progress, FirmwareStep::Restart, 1);
}

std::vector<HuskyInfo> listHuskys()
{
    std::vector<HuskyInfo> out;
    Usb().huskys([&](libusb_device_handle *h, const std::string &serial) {
        unsigned char v[3];
        std::string version;
        if (h && libusb_control_transfer(h, 0xc1, 0x17, 0, 0, v, 3, 1000) == 3)
            version = std::to_string(v[0]) + "." + std::to_string(v[1]) + "." + std::to_string(v[2]);
        out.push_back({serial, version});
    });
    return out;
}

void writeSamba(SerialLine &line, const FirmwareFile &f, const FirmwareProgress &progress)
{
    if (f.device != FirmwareDevice::Husky)
        throw FirmwareError(Kind::UnknownFile, "this firmware is for another device");
    Samba chip(line);
    report(progress, FirmwareStep::Erase, 0);
    chip.erase();
    std::string b = f.bytes;
    b.resize((b.size() + Samba::Page - 1) / Samba::Page * Samba::Page, '\xff');
    const size_t pages = b.size() / Samba::Page;
    for (size_t i = 0; i < pages; ++i) {
        report(progress, FirmwareStep::Write, double(i) / double(pages));
        chip.writePage(i, b.substr(i * Samba::Page, Samba::Page));
    }
    for (size_t i = 0; i < pages; ++i) {
        report(progress, FirmwareStep::Verify, double(i) / double(pages));
        if (chip.readPage(i) != b.substr(i * Samba::Page, Samba::Page))
            throw FirmwareError(Kind::Verify, "the flash does not contain what was written");
    }
    chip.startFromFlash(); // only now, until then it stays in the boot loader
    report(progress, FirmwareStep::Restart, 0);
    chip.reset();
}

void updateHusky(const std::string &serial, const std::string &port, const FirmwareFile &f, const FirmwareProgress &progress)
{
    if (f.device != FirmwareDevice::Husky)
        throw FirmwareError(Kind::UnknownFile, "this firmware is for another device");
    std::string at = port;
    if (at.empty()) {
        if (!serialDriverThere())
            throw FirmwareError(Kind::NoDriver, "the kernel has no driver for the boot loader (cdc_acm)");
        const auto before = sambaPorts();
        bool found = false;
        report(progress, FirmwareStep::Erase, 0);
        Usb().huskys([&](libusb_device_handle *h, const std::string &s) {
            if (!h || s != serial || found)
                return;
            found = true;
            // Erases itself and starts the boot loader. It may be gone before it
            // has answered, so only the port tells whether it worked.
            libusb_control_transfer(h, 0x41, 0x22, 3, 0, nullptr, 0, 2000);
        });
        if (!found)
            throw FirmwareError(Kind::NoDevice, "the Husky is not connected or cannot be opened");
        for (const auto end = Clock::now() + std::chrono::seconds(15); at.empty() && Clock::now() < end; sleep(100))
            for (const auto &p : sambaPorts())
                if (std::find(before.begin(), before.end(), p) == before.end())
                    at = p;
        if (at.empty())
            throw FirmwareError(Kind::NoBootLoader, "the boot loader does not appear");
    }
    {
        std::unique_ptr<SerialLine> line;
        for (int i = 0; !line; ++i) {
            sleep(500); // the access rights are set a little later
            try {
                line = openSerialPort(at, 115200);
            } catch (const TransportError &) {
                if (i == 9)
                    throw;
            }
        }
        writeSamba(*line, f, progress);
    }
    for (const auto end = Clock::now() + std::chrono::seconds(15); Clock::now() < end; sleep(300))
        for (const HuskyInfo &h : listHuskys())
            if (!h.version.empty() && (serial.empty() || h.serial == serial)) {
                report(progress, FirmwareStep::Restart, 1);
                return;
            }
    throw FirmwareError(Kind::NotBack, "the Husky has not come back, plug it in again");
}

void writePico(PicoFlash &flash, const FirmwareFile &f, const FirmwareProgress &progress)
{
    if (f.device != FirmwareDevice::Pico)
        throw FirmwareError(Kind::UnknownFile, "this firmware is for another device");
    constexpr uint32_t Sector = PicoFlash::Sector;
    std::string b = f.bytes;
    b.resize((b.size() + Sector - 1) / Sector * Sector, '\xff');
    const uint32_t sectors = uint32_t(b.size() / Sector);
    // The beginning goes first and comes back last: until then it starts its boot loader.
    for (uint32_t i = 0; i < sectors; ++i) {
        report(progress, FirmwareStep::Erase, double(i) / sectors);
        flash.erase(PicoFlash::Start + i * Sector, Sector);
    }
    for (uint32_t i = sectors; i-- > 0;) {
        report(progress, FirmwareStep::Write, 1 - double(i + 1) / sectors);
        flash.write(PicoFlash::Start + i * Sector, b.substr(i * Sector, Sector));
    }
    for (uint32_t i = 0; i < sectors; ++i) {
        report(progress, FirmwareStep::Verify, double(i) / sectors);
        if (flash.read(PicoFlash::Start + i * Sector, Sector) != b.substr(i * Sector, Sector))
            throw FirmwareError(Kind::Verify, "the flash does not contain what was written");
    }
    report(progress, FirmwareStep::Restart, 0);
    flash.restart();
}

int picosInBootLoader()
{
    int n = 0;
    Usb().devices(PicoVid, PicoPid, [&](libusb_device_handle *, const std::string &) { ++n; });
    return n;
}

void updatePico(const std::string &port, const FirmwareFile &f, const FirmwareProgress &progress)
{
    if (f.device != FirmwareDevice::Pico)
        throw FirmwareError(Kind::UnknownFile, "this firmware is for another device");
    if (picosInBootLoader() > (port.empty() ? 1 : 0))
        throw FirmwareError(Kind::SeveralDevices, "several Picos wait in the boot loader, leave only one");
    if (!port.empty()) {
        report(progress, FirmwareStep::Erase, 0);
        const auto line = openSerialPort(port, 1200); // asks for the boot loader
        try {
            line->read(200);
        } catch (const TransportError &) { // gone already
        }
        for (const auto end = Clock::now() + std::chrono::seconds(6); !picosInBootLoader(); sleep(200))
            if (Clock::now() > end)
                throw FirmwareError(Kind::NeedsButton, "this firmware does not start the boot loader, hold BOOTSEL while plugging it in");
        sleep(500); // the access rights are set a little later
    }
    bool found = false;
    Usb().devices(PicoVid, PicoPid, [&](libusb_device_handle *h, const std::string &) {
        if (!h || found)
            return;
        found = true;
        PicoUsb flash(h);
        writePico(flash, f, progress);
    });
    if (!found)
        throw FirmwareError(Kind::NoDevice, "the Pico is not connected or cannot be opened");
    for (const auto end = Clock::now() + std::chrono::seconds(10); Clock::now() < end; sleep(200))
        if (!listSerialPorts(BlueTag::Vid, BlueTag::Pid).empty()) {
            report(progress, FirmwareStep::Restart, 1);
            return;
        }
    throw FirmwareError(Kind::NotBack, "the Pico has not come back, plug it in again");
}

} // namespace properprobe
