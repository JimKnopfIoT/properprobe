// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "tap.h"

#include <memory>

namespace properprobe {

// All kinds of adapters behind one interface.
struct AdapterType {
    std::string id; // for the command line and project files
    std::string name;
    uint16_t vid, pid; // pid 0: several
};
struct AdapterInfo {
    AdapterType type;
    std::string description, serial; // empty if not readable
};

std::vector<AdapterType> adapterTypes();
const AdapterType *findAdapterType(const std::string &id);
std::vector<AdapterInfo> listAdapters();

// Opens at the fastest TCK that does not exceed hz; `actual` receives it.
std::unique_ptr<Transport> openAdapter(const std::string &id, const std::string &serial, double hz,
                                       double *actual = nullptr);

} // namespace properprobe
