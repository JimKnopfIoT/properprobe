// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "mpsse.h"

#include <string>

namespace properprobe {

struct FtdiProfile {
    const char *id;   // for the command line
    const char *name;
    uint16_t vid, pid;
    int channel;      // 0 = A, 1 = B
    uint16_t gpioValue, gpioDirection;
    bool imitation = false; // see MpsseConfig
};

const std::vector<FtdiProfile> &ftdiProfiles();
const FtdiProfile *findFtdiProfile(const std::string &id);

struct FtdiDeviceInfo {
    const FtdiProfile *profile;
    std::string description, serial; // empty if not readable
};

// Connected adapters with a known USB ID.
std::vector<FtdiDeviceInfo> listFtdiAdapters();

// An empty serial takes the first matching adapter.
std::unique_ptr<MpsseTransport> openFtdi(const FtdiProfile &p, const std::string &serial = {});

} // namespace properprobe
