// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "serialport.h"

#include <functional>
#include <stdexcept>

namespace properprobe {

// Puts new firmware on the adapters themselves, a JTAGulator, a ChipWhisperer
// Husky or a Raspberry Pi Pico (blueTag). All keep a boot loader that cannot be overwritten, so a failed
// attempt can always be repeated.
enum class FirmwareDevice { Jtagulator, Husky, Pico };

struct FirmwareFile {
    FirmwareDevice device;
    std::string version; // of the Husky only the day it was built, may be empty for the Pico
    std::string bytes;   // for the Pico as it will be in the flash
};

class FirmwareError : public std::runtime_error {
public:
    enum class Kind {
        UnknownFile, Damaged, OtherChipWhisperer, // about the file
        NoBootLoader, WrongChip, // nothing was changed
        TrialFailed,             // nothing was changed, the file does not run
        Transfer, Verify,        // repeat it
        NotBack,                 // written and verified, but the device has not come back
        NoDriver, NoDevice, SeveralDevices, NeedsButton, // nothing was changed
    };
    FirmwareError(Kind k, const std::string &what) : std::runtime_error(what), kind(k) {}
    const Kind kind;
};

// Recognises the device by the contents; throws FirmwareError.
FirmwareFile readFirmware(std::string bytes);

enum class FirmwareStep { Trial, Erase, Write, Verify, Restart };
using FirmwareProgress = std::function<void(FirmwareStep, double)>; // 0 to 1 within the step

// Loads the file into RAM first and only writes the EEPROM if it answers there.
void updateJtagulator(SerialLine &line, const FirmwareFile &f, const FirmwareProgress &progress = {}, bool trialOnly = false);

struct HuskyInfo {
    std::string serial, version; // empty if not readable
};
std::vector<HuskyInfo> listHuskys();
// A Husky without firmware is a serial port of this kind, but so are other
// devices with an Atmel chip.
constexpr uint16_t SambaVid = 0x03eb, SambaPid = 0x6124;

// Erases, writes, compares and restarts the chip whose boot loader is at `line`.
void writeSamba(SerialLine &line, const FirmwareFile &f, const FirmwareProgress &progress = {});
// All of it. With an empty serial, the Husky is already in its boot loader at `port`.
void updateHusky(const std::string &serial, const std::string &port, const FirmwareFile &f, const FirmwareProgress &progress = {});

// The flash of a Pico through its boot loader, in whole pages and sectors.
class PicoFlash {
public:
    static constexpr uint32_t Start = 0x10000000, Page = 256, Sector = 4096;
    virtual ~PicoFlash() = default;
    virtual void erase(uint32_t at, uint32_t size) = 0;
    virtual void write(uint32_t at, const std::string &data) = 0;
    virtual std::string read(uint32_t at, uint32_t size) = 0;
    virtual void restart() = 0;
};
void writePico(PicoFlash &flash, const FirmwareFile &f, const FirmwareProgress &progress = {});
int picosInBootLoader();
// All of it. With an empty port, the Pico was plugged in with BOOTSEL held.
// From the port of a running blueTag this only works if that knows 1200 baud.
void updatePico(const std::string &port, const FirmwareFile &f, const FirmwareProgress &progress = {});

} // namespace properprobe
