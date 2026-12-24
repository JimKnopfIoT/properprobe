// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace properprobe {

// A device that talks text over a serial line. Throws TransportError.
class SerialLine {
public:
    virtual ~SerialLine() = default;
    virtual void write(const std::string &text) = 0;
    virtual std::string read(int milliseconds) = 0; // what has arrived until then, returns early
    virtual void restart(int milliseconds) { (void)milliseconds; } // pulse on DTR, then this long to start
    virtual void drain() {} // returns when everything written has left the computer
};

struct SerialPortInfo {
    std::string path, name, serial;
};

// USB serial ports with these ids.
std::vector<SerialPortInfo> listSerialPorts(uint16_t vid, uint16_t pid);
// 8N1 without flow control. Opening raises DTR.
std::unique_ptr<SerialLine> openSerialPort(const std::string &path, int baud);

} // namespace properprobe
