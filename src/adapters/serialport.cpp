// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "serialport.h"

#include "tap.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>

#include <fcntl.h>
#include <linux/serial.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

namespace properprobe {
namespace {

namespace fs = std::filesystem;

std::string firstLine(const fs::path &p)
{
    std::ifstream f(p);
    std::string s;
    std::getline(f, s);
    return s;
}

class PosixPort : public SerialLine {
public:
    PosixPort(const std::string &path, int baud)
    {
        if (baud != 115200 && baud != 1200)
            throw TransportError("baud rate not supported");
        fd_ = ::open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
        if (fd_ < 0)
            throw TransportError("cannot open " + path + ": " + std::strerror(errno));
        termios t{};
        if (::ioctl(fd_, TIOCEXCL) < 0 || ::tcgetattr(fd_, &t) < 0)
            fail("set up");
        ::cfmakeraw(&t);
        t.c_cflag |= CLOCAL | CREAD;
        t.c_cflag &= ~tcflag_t(CRTSCTS | CSTOPB);
        ::cfsetispeed(&t, baud == 1200 ? B1200 : B115200);
        ::cfsetospeed(&t, baud == 1200 ? B1200 : B115200);
        if (::tcsetattr(fd_, TCSANOW, &t) < 0)
            fail("set up");
        ::tcflush(fd_, TCIOFLUSH);
        serial_struct ss{}; // short answers at once, not after 16 ms; works without it too
        if (::ioctl(fd_, TIOCGSERIAL, &ss) == 0) {
            ss.flags |= ASYNC_LOW_LATENCY;
            ::ioctl(fd_, TIOCSSERIAL, &ss);
        }
    }
    ~PosixPort() override { ::close(fd_); }
    PosixPort(const PosixPort &) = delete;
    PosixPort &operator=(const PosixPort &) = delete;

    void write(const std::string &text) override
    {
        for (size_t at = 0; at < text.size();) {
            const ssize_t n = ::write(fd_, text.data() + at, text.size() - at);
            if (n > 0)
                at += size_t(n);
            else if (n < 0 && errno != EAGAIN && errno != EINTR)
                throw TransportError(std::string("cannot write: ") + std::strerror(errno));
            else if (!wait(POLLOUT, 1000))
                throw TransportError("adapter does not answer");
        }
    }
    std::string read(int milliseconds) override
    {
        if (!wait(POLLIN, milliseconds))
            return {};
        char b[4096];
        const ssize_t n = ::read(fd_, b, sizeof b);
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            return {};
        if (n <= 0) // unplugged
            throw TransportError("the serial port is gone");
        return {b, size_t(n)};
    }
    void restart(int milliseconds) override
    {
        const int dtr = TIOCM_DTR;
        ::ioctl(fd_, TIOCMBIS, &dtr);
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        ::ioctl(fd_, TIOCMBIC, &dtr);
        std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
        ::tcflush(fd_, TCIOFLUSH);
    }
    void drain() override
    {
        if (::tcdrain(fd_) < 0 && errno != EINTR)
            throw TransportError(std::string("cannot write: ") + std::strerror(errno));
    }

private:
    bool wait(short what, int milliseconds)
    {
        pollfd p{fd_, what, 0};
        return ::poll(&p, 1, milliseconds) > 0;
    }
    [[noreturn]] void fail(const std::string &what)
    {
        const std::string why = std::strerror(errno);
        ::close(fd_);
        throw TransportError("cannot " + what + " the serial port: " + why);
    }
    int fd_ = -1;
};

} // namespace

std::vector<SerialPortInfo> listSerialPorts(uint16_t vid, uint16_t pid)
{
    std::vector<SerialPortInfo> out;
    std::error_code e;
    for (const auto &entry : fs::directory_iterator("/sys/class/tty", e)) {
        fs::path p = fs::canonical(entry.path() / "device", e);
        if (e)
            continue;
        for (int i = 0; i < 3 && !fs::exists(p / "idVendor", e); ++i) // the port, the interface, the device
            p = p.parent_path();
        if (!fs::exists(p / "idVendor", e))
            continue;
        char id[10];
        std::snprintf(id, sizeof id, "%04x:%04x", unsigned(vid), unsigned(pid));
        if (firstLine(p / "idVendor") + ":" + firstLine(p / "idProduct") == id)
            out.push_back({"/dev/" + entry.path().filename().string(), firstLine(p / "product"), firstLine(p / "serial")});
    }
    std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) { return a.path < b.path; });
    return out;
}

std::unique_ptr<SerialLine> openSerialPort(const std::string &path, int baud) { return std::make_unique<PosixPort>(path, baud); }

} // namespace properprobe
