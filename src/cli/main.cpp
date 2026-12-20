// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters.h"
#include "chain.h"
#include "pins.h"
#include "simchain.h"

#include <chrono>
#include <cstdio>
#include <cstring>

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

int main(int argc, char **argv)
{
    try {
        if (argc == 3 && !std::strcmp(argv[1], "info"))
            return info(argv[2]);
        if (argc >= 3 && !std::strcmp(argv[1], "sim"))
            return simulate(argc - 2, argv + 2);
        if (argc == 2 && !std::strcmp(argv[1], "list"))
            return list();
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
                         "Options: --adapter ID  --serial S  --freq HZ (default 1000000)  --bsdl NUMBER=FILE\n");
    return 2;
}
