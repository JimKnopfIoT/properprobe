// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters.h"

#include "bluetag.h"
#include "ftdi_adapter.h"
#include "jlink_adapter.h"
#include "jtagulator.h"

namespace properprobe {
namespace {

const AdapterType Jlink{"jlink", "SEGGER J-Link", 0x1366, 0};
// Not in listAdapters(), as its ids do not tell it from other serial adapters.
const AdapterType JtagulatorType{"jtagulator", "JTAGulator", Jtagulator::Vid, Jtagulator::Pid};
// Not in the list either, as its channels have to be known.
const AdapterType BlueTagType{"bluetag", "blueTag", BlueTag::Vid, BlueTag::Pid};

AdapterType typeOf(const FtdiProfile &p) { return {p.id, p.name, p.vid, p.pid}; }

} // namespace

std::vector<AdapterType> adapterTypes()
{
    std::vector<AdapterType> out{Jlink, JtagulatorType, BlueTagType};
    for (const auto &p : ftdiProfiles())
        out.push_back(typeOf(p));
    return out;
}

const AdapterType *findAdapterType(const std::string &id)
{
    static const auto types = adapterTypes();
    for (const auto &t : types)
        if (t.id == id)
            return &t;
    return nullptr;
}

std::vector<AdapterInfo> listAdapters()
{
    std::vector<AdapterInfo> out;
    for (const auto &serial : listJlinks())
        out.push_back({Jlink, "J-Link", serial});
    for (const auto &d : listFtdiAdapters())
        out.push_back({typeOf(*d.profile), d.description, d.serial});
    return out;
}

std::unique_ptr<Transport> openAdapter(const std::string &id, const std::string &serial, double hz, double *actual)
{
    if (id == Jlink.id)
        return openJlink(serial, hz, actual);
    if (id == JtagulatorType.id) {
        if (actual)
            *actual = 0; // it has a fixed one
        return openJtagulator(serial);
    }
    if (id == BlueTagType.id) {
        if (actual)
            *actual = 0;
        return openBlueTag(serial);
    }
    const FtdiProfile *p = findFtdiProfile(id);
    if (!p)
        throw TransportError("unknown adapter '" + id + "'");
    auto t = openFtdi(*p, serial);
    const double hzSet = t->setFrequency(hz);
    if (actual)
        *actual = hzSet;
    return t;
}

} // namespace properprobe
