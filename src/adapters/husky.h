// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <string>
#include <vector>

struct libusb_device_handle;

namespace properprobe {

// Folders, searched with their subfolders, for bitstream.bit of the
// ChipWhisperer software 7. Set before an adapter is opened.
void setHuskyFolders(std::vector<std::string> folders);

// The newest usable file in these folders; empty if there is none.
std::string findHuskyBitstream(const std::vector<std::string> &folders);

// The configuration data for the FPGA of a Husky from a .bit file. Throws
// TransportError if it is for something else, damaged or too old.
std::string huskyBitstream(const std::string &file);

// Loads the FPGA of a freshly connected ChipWhisperer Husky, routes JTAG to its
// upper header and switches it to MPSSE mode. It then leaves the USB and comes
// back as a new device. Everything is lost when it is unplugged.
void switchHuskyToJtag(libusb_device_handle *dev);

} // namespace properprobe
