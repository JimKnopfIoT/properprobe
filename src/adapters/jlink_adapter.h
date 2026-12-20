// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "tap.h"

#include <memory>

namespace properprobe {

// Serial numbers of the connected J-Links, "" if one is not readable.
std::vector<std::string> listJlinks();

// Opens a J-Link at the fastest TCK that does not exceed hz. An empty serial
// takes the first one. Never touches the reset line or the target supply.
// `actual` receives the TCK in Hz.
std::unique_ptr<Transport> openJlink(const std::string &serial, double hz, double *actual = nullptr);

// Speed value for the adapter in kHz. The clock is freq / divider.
uint16_t jlinkSpeed(double hz, uint32_t freq, uint16_t minDivider, double *actual);

} // namespace properprobe
