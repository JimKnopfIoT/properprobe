// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "jtagulator.h"

namespace properprobe {

// A Raspberry Pi Pico with the blueTag firmware (2.1): finds JTAG and SWD pins
// through its text menu, and is a fast adapter afterwards. 3.3 V only.
// Throws TransportError.
class BlueTag : public UartFinder {
public:
    static constexpr int Channels = 16;
    static constexpr uint16_t Vid = 0x1209, Pid = 0xa0d1;
    // Opens the port, again after the device has left the USB for a moment.
    using Opener = std::function<std::unique_ptr<SerialLine>()>;

    explicit BlueTag(Opener open);
    ~BlueTag() override;
    const std::string &version() const { return version_; }

    struct Found {
        JtagPins jtag;
        SwdPins swd;
        std::vector<uint32_t> ids; // nearest to TDO first
    };
    // Tries the channels from 0 on. It cannot be stopped: if `progress` returns
    // false, the device goes on alone and has to be plugged in again.
    std::vector<Found> searchJtag(int channels, const std::function<bool(double)> &progress = {});
    std::vector<Found> searchSwd(int channels, const std::function<bool(double)> &progress = {});

    // UART needs our firmware, 2.1.2 cannot do it: "firmware" in the error.
    int maxBaud() const override { return 1000000; }
    std::vector<UartPins> listenUart(int first, int last, double seconds, const std::function<bool(double)> &progress = {}) override;
    void openTerminal(const UartPins &pins) override;
    void closeTerminal() override;
    void send(const std::string &text) override;
    std::string receive(int milliseconds) override;

    // Finds the pins once more and then works as an adapter until it is unplugged.
    void openJtag(int channels);
    void clock(const Bits &tms, const Bits &tdi, Bits *tdo);

private:
    std::string until(const std::string &end, int milliseconds);
    std::string ask(const std::string &text, const std::string &end, int milliseconds = 2000);
    std::vector<Found> search(char command, int channels, const std::function<bool(double)> &progress);
    void needMenu();
    Opener open_;
    std::unique_ptr<SerialLine> line_;
    std::string version_, early_;
    bool adapter_ = false; // no longer in the menu
    bool terminal_ = false;
};

// `address` is the channels of TDI, TDO, TCK and TMS, for example "2,3,1,0". The
// serial number is of no use, the firmware makes up a new one every time.
std::string blueTagAddress(const JtagPins &pins);
std::unique_ptr<Transport> openBlueTag(const std::string &address);
std::unique_ptr<Transport> openBlueTag(BlueTag::Opener open, int channels);

} // namespace properprobe
