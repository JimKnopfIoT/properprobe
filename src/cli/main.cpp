// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters.h"
#include "bluetag.h"
#include "husky.h"
#include "chain.h"
#include "firmware.h"
#include "jtagulator.h"
#include "match.h"
#include "pins.h"
#include "simchain.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

using namespace properprobe;

static int info(const char *path)
{
    const Bsdl b = loadBsdl(path);
    const auto pins = buildPinMap(b);
    size_t seen = 0;
    for (const auto &p : pins)
        seen += p.observable();
    std::printf("Entity:    %s\nPackage:   %s\nIR length: %d\nSAMPLE:    %s\nBoundary:  %d cells\n"
                "Ports:     %zu, %zu observable\n",
                b.entity.c_str(), b.defaultPackage.c_str(), b.irLength, b.sampleOpcode().c_str(),
                b.boundaryLength, pins.size(), seen);
    for (const auto &id : b.idcodes)
        std::printf("IDCODE:    %s\n", id.c_str());
    for (const auto &w : b.warnings)
        std::printf("Warning:   %s\n", w.c_str());
    return 0;
}

// With `last`, only pins that changed since then.
static void printPins(size_t dev, const Bsdl &b, const Bits &now, const Bits *last)
{
    for (const auto &p : buildPinMap(b)) {
        if (!p.observable())
            continue;
        const PinState v = decodePin(b, p, now);
        if (last && decodePin(b, p, *last) == v)
            continue;
        std::printf("dev%zu  %-8s %-24s in=%s out=%s\n", dev, p.pins.empty() ? "?" : p.pins[0].c_str(),
                    p.port.c_str(), v.input ? (*v.input ? "1" : "0") : "-", toString(v.output));
    }
}

static int simulate(int n, char **files)
{
    SimChain sim;
    std::vector<std::shared_ptr<const Bsdl>> bsdl;
    for (int i = 0; i < n; ++i) {
        bsdl.push_back(std::make_shared<Bsdl>(loadBsdl(files[i])));
        Bits &cells = sim.add(bsdl.back()).boundary;
        for (size_t k = 0; k < cells.size(); ++k)
            cells[k] = (k / 3) & 1; // arbitrary but repeatable pattern
    }
    Chain chain(sim);
    chain.detect();
    std::printf("%zu device(s), %d IR bits in total\n", chain.devices().size(), chain.totalIrLength());
    for (size_t i = 0; i < bsdl.size(); ++i)
        chain.assign(i, bsdl[i]);
    chain.arm();
    const Sample s = chain.sample();
    if (s.status != SampleStatus::Ok) {
        std::fprintf(stderr, "%s\n", s.message.c_str());
        return 1;
    }
    for (size_t i = 0; i < bsdl.size(); ++i)
        printPins(i, *bsdl[i], s.boundary[i], nullptr);
    return 0;
}

struct Options {
    const AdapterType *adapter = nullptr;
    std::string serial;
    double frequency = 1e6;
    long count = 1;
    std::vector<std::pair<size_t, std::string>> bsdl; // device number, file
};

static Options parseOptions(int argc, char **argv)
{
    Options o;
    for (int i = 0; i < argc; ++i) {
        const std::string a = argv[i];
        if (i + 1 >= argc)
            throw std::runtime_error("missing value after " + a);
        const std::string v = argv[++i];
        try {
            if (a == "--adapter") {
                o.adapter = findAdapterType(v);
                if (!o.adapter)
                    throw std::runtime_error("unknown adapter '" + v + "', see 'properprobe-cli list'");
            } else if (a == "--serial") {
                o.serial = v;
            } else if (a == "--fpga") {
                setHuskyFolders({v});
            } else if (a == "--freq") {
                o.frequency = std::stod(v);
            } else if (a == "--count") {
                o.count = std::stol(v);
            } else if (a == "--bsdl") {
                const size_t eq = v.find('=');
                if (eq == std::string::npos)
                    throw std::runtime_error("--bsdl needs NUMBER=FILE");
                o.bsdl.emplace_back(std::stoul(v.substr(0, eq)), v.substr(eq + 1));
            } else {
                throw std::runtime_error("unknown option " + a);
            }
        } catch (const std::logic_error &) { // from std::sto*
            throw std::runtime_error("bad number in '" + a + " " + v + "'");
        }
    }
    if (!o.adapter) {
        const auto found = listAdapters();
        if (found.empty())
            throw std::runtime_error("no known adapter found");
        for (const auto &d : found)
            if (d.type.vid != found[0].type.vid || d.type.pid != found[0].type.pid)
                throw std::runtime_error("several adapters found, choose one with --adapter");
        o.adapter = findAdapterType(found[0].type.id);
    }
    return o;
}

static int list()
{
    std::printf("Connected:\n");
    const auto found = listAdapters();
    for (const auto &d : found)
        std::printf("  %-14s %s  [%s] serial '%s'\n", d.type.id.c_str(), d.type.name.c_str(), d.description.c_str(),
                    d.serial.c_str());
    if (found.empty())
        std::printf("  none\n");
    std::printf("Supported:\n");
    for (const auto &t : adapterTypes()) {
        std::printf("  %-14s %s (%04x:", t.id.c_str(), t.name.c_str(), t.vid);
        if (t.pid)
            std::printf("%04x)\n", t.pid);
        else
            std::printf("*)\n");
    }
    return 0;
}

static int hardware(bool sampling, int argc, char **argv)
{
    const Options o = parseOptions(argc, argv);
    double tck = 0;
    const auto dev = openAdapter(o.adapter->id, o.serial, o.frequency, &tck);
    std::printf("%s, TCK %.0f Hz\n", o.adapter->name.c_str(), tck);
    Chain chain(*dev);
    chain.detect();
    for (const auto &[n, file] : o.bsdl) {
        if (n >= chain.devices().size())
            throw std::runtime_error("there is no device " + std::to_string(n));
        auto b = std::make_shared<Bsdl>(loadBsdl(file));
        const auto &id = chain.devices()[n].idcode;
        if (id && !b->idcodes.empty() && !b->matchesIdcode(*id))
            throw std::runtime_error(file + " does not match the IDCODE of device " + std::to_string(n));
        chain.assign(n, b);
    }
    std::printf("%zu device(s), %d IR bits in total\n", chain.devices().size(), chain.totalIrLength());
    for (size_t i = 0; i < chain.devices().size(); ++i) {
        const Device &d = chain.devices()[i];
        if (d.idcode)
            std::printf("  dev%zu  IDCODE 0x%08X  IR %d  %s\n", i, *d.idcode, d.irLength,
                        d.bsdl ? d.bsdl->entity.c_str() : "");
        else
            std::printf("  dev%zu  no IDCODE          IR %d\n", i, d.irLength);
    }
    if (!sampling)
        return 0;
    for (size_t i = 0; i < chain.devices().size(); ++i) {
        const auto b = chain.devices()[i].bsdl;
        if (b && chain.measureBoundary(i, b->boundaryLength) != b->boundaryLength)
            throw std::runtime_error("the boundary register of device " + std::to_string(i) + " does not have "
                                     + std::to_string(b->boundaryLength) + " cells, wrong BSDL file");
    }

    chain.arm();
    std::vector<Bits> last(chain.devices().size());
    long good = 0;
    const auto start = std::chrono::steady_clock::now();
    const auto seconds = [&] {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    };
    for (long k = 0; k < o.count; ++k) {
        const Sample s = chain.sample();
        if (s.status != SampleStatus::Ok) {
            std::printf("%.6f  %s\n", seconds(), s.message.c_str());
            continue;
        }
        ++good;
        if (s.boundary == last)
            continue;
        std::printf("--- %.6f s\n", seconds());
        for (size_t i = 0; i < s.boundary.size(); ++i)
            if (!s.boundary[i].empty())
                printPins(i, *chain.devices()[i].bsdl, s.boundary[i], last[i].empty() ? nullptr : &last[i]);
        last = s.boundary;
    }
    if (o.count > 1)
        std::printf("%ld of %ld samples valid, %.1f per second\n", good, o.count, double(o.count) / seconds());
    return good ? 0 : 1;
}

// The same with a blueTag, which has fewer choices.
static int blueTagPins(const std::string &path, const std::string &kind, int first, int last)
{
    if (first != 0 || (kind != "jtag" && kind != "swd"))
        throw std::runtime_error("a blueTag searches for jtag or swd, from channel 0 on");
    BlueTag b([&] { return openSerialPort(path, 115200); });
    std::printf("blueTag, firmware %s\n", b.version().empty() ? "unknown" : b.version().c_str());
    const auto progress = [](double p) {
        std::fprintf(stderr, "\r%3.0f %%", p * 100);
        return true;
    };
    const int channels = std::min(last + 1, BlueTag::Channels);
    const auto found = kind == "swd" ? b.searchSwd(channels, progress) : b.searchJtag(channels, progress);
    std::fprintf(stderr, "\r");
    for (const auto &f : found) {
        if (kind == "swd")
            std::printf("SWCLK GP%d  SWDIO GP%d\n", f.swd.swclk, f.swd.swdio);
        else
            std::printf("TDI GP%d  TDO GP%d  TCK GP%d  TMS GP%d   --adapter bluetag --serial %s\n", f.jtag.tdi, f.jtag.tdo, f.jtag.tck,
                        f.jtag.tms, blueTagAddress(f.jtag).c_str());
        for (uint32_t id : f.ids)
            std::printf("  0x%08X  %s\n", unsigned(id), manufacturer(id));
    }
    if (found.empty())
        std::printf("Nothing found\n");
    return found.empty();
}

// Finds the JTAG, SWD or UART pins of an unknown board with a JTAGulator.
static int searchPins(int argc, char **argv)
{
    double volts = 0;
    int first = 0, last = Jtagulator::Channels - 1;
    std::string port, kind = "jtag";
    for (int i = 0; i + 1 < argc; i += 2) {
        const std::string a = argv[i], v = argv[i + 1];
        const size_t dash = v.find('-');
        if (a == "--volts")
            volts = std::stod(v);
        else if (a == "--port")
            port = v;
        else if (a == "--for" && (v == "jtag" || v == "bypass" || v == "swd" || v == "uart"))
            kind = v;
        else if (a == "--channels" && dash != std::string::npos)
            first = std::stoi(v), last = std::stoi(v.substr(dash + 1));
        else
            throw std::runtime_error("cannot use " + a + " " + v);
    }
    if (argc % 2 || volts == 0)
        throw std::runtime_error("--volts is needed, the signal level of the board");
    for (const auto &p : listSerialPorts(BlueTag::Vid, BlueTag::Pid))
        if (p.path == port || (port.empty() && listSerialPorts(Jtagulator::Vid, Jtagulator::Pid).empty())) {
            if (volts != 3.3)
                throw std::runtime_error("a blueTag works with 3.3 volts only");
            return blueTagPins(p.path, kind, first, last);
        }
    if (port.empty()) {
        const auto ports = listSerialPorts(Jtagulator::Vid, Jtagulator::Pid);
        if (ports.size() != 1)
            throw std::runtime_error(ports.empty() ? "no JTAGulator or blueTag found" : "several serial ports found, choose one with --port");
        port = ports[0].path;
    }
    Jtagulator j(openSerialPort(port, 115200));
    std::printf("JTAGulator, firmware %s\n", j.version().c_str());
    j.setVoltage(volts);
    const auto show = [](double p) { std::fprintf(stderr, "\r%3.0f %%", p * 100); return true; };
    const auto print = [](const PinReport &r) {
        for (const auto &v : r.ids)
            std::printf("  IDCODE 0x%08X  %d of %d readings\n", v.id, v.votes, r.reads);
    };
    if (kind == "swd") {
        const auto pins = j.searchSwd(first, last, show);
        std::fprintf(stderr, "\r     \r");
        for (const SwdPins &p : pins) {
            std::printf("SWCLK %d  SWDIO %d\n", p.swclk, p.swdio);
            print(j.judge(p, 10));
        }
        if (pins.empty())
            std::printf("no SWD found on channels %d to %d\n", first, last);
        std::printf("Switch the board off and on before using JTAG.\n");
        return pins.empty();
    }
    if (kind == "uart") {
        std::printf("Listening for 30 seconds, switch the board off and on now.\n");
        const auto pins = j.listenUart(first, last, 30, show);
        std::fprintf(stderr, "\r     \r");
        for (UartPins p : pins) {
            if (p.baud <= Jtagulator::MaxBaud)
                p.rxd = j.findRxd(p, first, last, nullptr, show);
            std::printf("\rTXD %d  RXD %d  %d baud\n", p.txd, p.rxd, p.baud);
        }
        if (pins.empty())
            std::printf("no UART found on channels %d to %d\n", first, last);
        return pins.empty();
    }
    const auto found = kind == "bypass" ? j.searchBypass(first, last, show) : j.search(first, last, show);
    std::fprintf(stderr, "\r     \r");
    if (found.empty())
        std::printf("no JTAG found on channels %d to %d\n", first, last);
    for (JtagPins p : found) {
        if (p.tdi < 0)
            p.tdi = j.findTdi(p, first, last);
        const PinReport r = j.judge(p, 10);
        std::printf("TDI %d  TDO %d  TCK %d  TMS %d\n", p.tdi, p.tdo, p.tck, p.tms);
        print(r);
        if (r.ids.empty())
            std::printf("  %d chip(s) without IDCODE\n", j.testBypass(p));
        else if (!r.reliable())
            std::printf("  The readings differ: use shorter wires and keep TDO away from TCK.\n");
    }
    return found.empty();
}

// New firmware for the adapter itself. Only looks at the file without --write.
static int firmware(int argc, char **argv)
{
    bool write = false, trial = false;
    std::string port, serial;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--write")
            write = true;
        else if (a == "--trial")
            trial = true;
        else if (a == "--port" && i + 1 < argc)
            port = argv[++i];
        else if (a == "--serial" && i + 1 < argc)
            serial = argv[++i];
        else
            throw std::runtime_error("cannot use " + a);
    }
    std::ifstream in(argv[0], std::ios::binary);
    if (!in)
        throw std::runtime_error(std::string("cannot read ") + argv[0]);
    const FirmwareFile f = readFirmware({std::istreambuf_iterator<char>(in), {}});
    const bool husky = f.device == FirmwareDevice::Husky;
    const bool pico = f.device == FirmwareDevice::Pico;
    std::printf("Firmware for a %s %s, %zu bytes\n", pico ? "Raspberry Pi Pico, blueTag" : husky ? "ChipWhisperer Husky, built on" : "JTAGulator, version", f.version.c_str(), f.bytes.size());
    if ((husky || pico) && trial)
        throw std::runtime_error("--trial works with a JTAGulator only");
    if (!write && !trial)
        return 0;
    const auto show = [](FirmwareStep s, double p) {
        static const char *const names[] = {"Trial in RAM", "Erasing", "Writing", "Comparing", "Restarting"};
        std::fprintf(stderr, "\r%-13s %3.0f %%", names[int(s)], p * 100);
    };
    if (pico) {
        if (port.empty() && !picosInBootLoader()) {
            const auto ports = listSerialPorts(BlueTag::Vid, BlueTag::Pid);
            if (ports.size() != 1)
                throw std::runtime_error(ports.empty() ? "no Pico found, hold BOOTSEL while plugging it in" : "several blueTags found, choose one with --port");
            port = ports[0].path;
        }
        updatePico(port, f, show);
    } else if (husky) {
        if (port.empty() && serial.empty()) {
            const auto all = listHuskys();
            if (all.size() != 1)
                throw std::runtime_error(all.empty() ? "no Husky found; one in its boot loader needs --port" : "several Huskys found, choose one with --serial");
            serial = all[0].serial;
        }
        updateHusky(serial, port, f, show);
    } else {
        if (port.empty()) {
            const auto ports = listSerialPorts(Jtagulator::Vid, Jtagulator::Pid);
            if (ports.size() != 1)
                throw std::runtime_error(ports.empty() ? "no JTAGulator found" : "several serial ports found, choose one with --port");
            port = ports[0].path;
        }
        const auto line = openSerialPort(port, 115200);
        updateJtagulator(*line, f, show, !write);
    }
    std::fprintf(stderr, "\r                    \r");
    std::printf(write ? "Written and checked.\n" : "It runs. Nothing was written, the old version is back after a restart.\n");
    return 0;
}

int main(int argc, char **argv)
{
    try {
        if (argc == 3 && !std::strcmp(argv[1], "info"))
            return info(argv[2]);
        if (argc >= 3 && !std::strcmp(argv[1], "sim"))
            return simulate(argc - 2, argv + 2);
        if (argc == 2 && !std::strcmp(argv[1], "list"))
            return list();
        if (argc >= 2 && !std::strcmp(argv[1], "pins"))
            return searchPins(argc - 2, argv + 2);
        if (argc >= 3 && !std::strcmp(argv[1], "firmware"))
            return firmware(argc - 2, argv + 2);
        if (argc >= 2 && (!std::strcmp(argv[1], "detect") || !std::strcmp(argv[1], "sample")))
            return hardware(argv[1][0] == 's', argc - 2, argv + 2);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Error: %s\n", e.what());
        return 1;
    }
    std::fprintf(stderr, "Usage: properprobe-cli info FILE.bsd\n"
                         "       properprobe-cli sim FILE.bsd [FILE.bsd ...]   simulated chain, first file nearest to TDO\n"
                         "       properprobe-cli list\n"
                         "       properprobe-cli detect [options]\n"
                         "       properprobe-cli sample --bsdl 0=FILE.bsd [--count N] [options]   prints pins, then changes\n"
                         "       properprobe-cli pins --volts 3.3 [--for jtag|bypass|swd|uart] [--channels 0-23] [--port /dev/ttyUSB0]   with a JTAGulator or blueTag\n"
                         "       properprobe-cli firmware FILE [--trial | --write] [--port P] [--serial S]   for a JTAGulator, Husky or Pico itself\n"
                         "Options: --adapter ID  --serial S  --freq HZ (default 1000000)  --bsdl NUMBER=FILE\n"
                         "         --fpga FOLDER with bitstream.bit of the ChipWhisperer software, for a Husky\n");
    return 2;
}
