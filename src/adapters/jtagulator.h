// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "serialport.h"
#include "tap.h"

#include <chrono>
#include <functional>

namespace properprobe {

struct JtagPins {
    int tdi = -1, tdo = -1, tck = -1, tms = -1; // channels, -1: unknown
    bool operator==(const JtagPins &) const = default;
};

struct SwdPins {
    int swclk = -1, swdio = -1;
    bool operator==(const SwdPins &) const = default;
};

// Named as seen from the board: it sends on txd.
struct UartPins {
    int txd = -1, rxd = -1, baud = 0;
    bool operator==(const UartPins &) const = default;
};

// The same answer several times in a row tells how good the wiring is.
struct IdVote {
    uint32_t id = 0;
    int votes = 0;
};
struct PinReport {
    JtagPins pins;
    std::vector<IdVote> ids; // the most frequent answer for every chip, nearest to TDO first
    int reads = 0;
    bool reliable() const; // every answer was the same, and there was one
};

// Finds the UART pins of a board and talks to it.
class UartFinder {
public:
    virtual ~UartFinder() = default;
    virtual int maxBaud() const = 0; // for the terminal
    // Listens without driving any channel until the board has sent something,
    // `seconds` at most. rxd stays unknown.
    virtual std::vector<UartPins> listenUart(int first, int last, double seconds, const std::function<bool(double)> &progress = {}) = 0;
    // The channel on which the board answers to the return key, or -1. `sample`
    // gets what it sent meanwhile.
    int findRxd(const UartPins &pins, int first, int last, std::string *sample = nullptr,
                const std::function<bool(double)> &progress = {});
    // Connects the board to send() and receive(). Without rxd it only listens.
    virtual void openTerminal(const UartPins &pins) = 0;
    virtual void closeTerminal() = 0;
    virtual void send(const std::string &text) = 0;
    virtual std::string receive(int milliseconds) = 0;
};

// Finds the JTAG, SWD or UART pins of an unknown board with a JTAGulator, through the text
// menu of its original firmware (1.11 and 1.12). Throws TransportError.
class Jtagulator : public UartFinder {
public:
    static constexpr int Channels = 24;
    static constexpr uint16_t Vid = 0x0403, Pid = 0x6001; // any FT232R, not only this device

    explicit Jtagulator(std::unique_ptr<SerialLine> line); // it restarts when the port is opened
    ~Jtagulator();                                         // takes the voltage away
    const std::string &version() const { return version_; }
    void setVoltage(double volts); // 1.4 to 3.3

    // Tries all assignments of the channels, without TDI, which this cannot tell.
    // `progress` gets 0 to 1 and returns false to stop.
    std::vector<JtagPins> search(int first, int last, const std::function<bool(double)> &progress = {});
    std::vector<uint32_t> readIds(const JtagPins &pins);
    // The channel through which data comes out again, or -1.
    int findTdi(const JtagPins &pins, int first, int last, const std::function<bool(double)> &progress = {});
    // Also finds chips without IDCODE, and TDI at once, but tries every channel for it.
    std::vector<JtagPins> searchBypass(int first, int last, const std::function<bool(double)> &progress = {});
    // Chips in the chain, or -1 if the data does not come back.
    int testBypass(const JtagPins &pins);

    // Switches a chip that has both to SWD. It answers to JTAG again after the
    // power was off, so search for JTAG first.
    std::vector<SwdPins> searchSwd(int first, int last, const std::function<bool(double)> &progress = {});
    std::vector<uint32_t> readSwdId(const SwdPins &pins);

    static constexpr int MaxBaud = 307200;
    int maxBaud() const override { return MaxBaud; }
    std::vector<UartPins> listenUart(int first, int last, double seconds, const std::function<bool(double)> &progress = {}) override;
    void openTerminal(const UartPins &pins) override;
    void closeTerminal() override;
    void send(const std::string &text) override;
    std::string receive(int milliseconds) override;

    // Lets the board be used through clock() like with any other adapter.
    void openJtag(const JtagPins &pins); // all four must be known
    void closeJtag();
    void clock(const Bits &tms, const Bits &tdi, Bits *tdo);

    static double bypassSeconds(int first, int last); // how long searchBypass() will take

    PinReport judge(const JtagPins &pins, int reads);
    PinReport judge(const SwdPins &pins, int reads); // without `pins`

private:
    std::string ask(const std::string &text, const std::string &end, int milliseconds = 3000);
    std::string until(const std::string &end, int milliseconds);
    enum class Menu { Main, Jtag, Swd, Uart };
    static const std::string &prompt(Menu m);
    void menu(Menu m);
    std::string testChain(const JtagPins &pins);
    // Starts a search from its first question on, returns all it said.
    std::string scan(const std::string &command, int first, int last, double all, int perDash,
                     const std::function<bool(double)> &progress);
    static PinReport vote(const std::vector<std::vector<uint32_t>> &all);
    std::unique_ptr<SerialLine> line_;
    std::string version_, early_;
    Menu menu_ = Menu::Main;
    bool powered_ = false, terminal_ = false, shifting_ = false;
};

// Shifts with the OpenOCD protocol of the Bus Pirate. False if the answer is wrong;
// `part`: how many of the bits left go into the next packet, `wholeHead`: the
// answer has to repeat the length completely.
bool shiftBits(SerialLine &line, const Bits &tms, const Bits &tdi, Bits *tdo, size_t (*part)(size_t left), bool wholeHead);

// `address` is the serial number, the voltage and the channels of TDI, TDO, TCK
// and TMS, for example "A1B2C3@3.3:0,22,7,11".
std::string jtagulatorAddress(const std::string &serial, double volts, const JtagPins &pins);
std::unique_ptr<Transport> openJtagulator(const std::string &address);
std::unique_ptr<Transport> openJtagulator(std::unique_ptr<SerialLine> line, double volts, const JtagPins &pins);

// Answers like firmware 1.12 with a board connected, for tests and the demo.
class SimJtagulator : public SerialLine {
public:
    JtagPins pins{2, 9, 6, 13};
    std::vector<uint32_t> ids{0x3ba00477, 0x16410041};
    int chips = 1;       // in the chain if there are no ids
    bool swd = true;     // SWD on TCK and TMS, as in most ARM chips
    UartPins uart{16, 19, 115200};
    Transport *chain = nullptr; // what is connected in JTAG operation
    bool chatty = true;  // sends without being asked
    int noise = 0;       // every n-th reading suffers from crosstalk, 0: none
    bool silent = false; // no answer at all
    int pause = 0;       // milliseconds per 100 tries

    void write(const std::string &text) override;
    std::string read(int milliseconds) override;

private:
    void line(const std::string &s);
    void idle();
    void hear(char c); // the board, through the terminal
    void shift(uint8_t c); // JTAG operation
    std::vector<uint8_t> packet_;
    UartPins open_;
    std::chrono::steady_clock::time_point spoke_;
    std::string listIds();
    std::string swdAnswer(); // switches the chip
    bool right(const std::vector<int> &v, bool withTdi) const;
    std::string out_, in_, state_ = "off";
    char kind_ = 0;        // the running search: I, B or S
    bool switched_ = false; // the chip no longer answers to JTAG
    std::vector<int> values_;
    double volts_ = 0;
    int first_ = 0, last_ = 0, tries_ = 0, left_ = 0, readings_ = 0;
};

} // namespace properprobe
