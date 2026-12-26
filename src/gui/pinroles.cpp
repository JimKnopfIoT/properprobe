// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pinroles.h"

#include "compat.h"
#include "queries.h"

using namespace properprobe;

PinRoles::PinRoles(Worker &worker, std::function<std::vector<Device>()> chips) : worker_(worker), chips_(std::move(chips)) {}

int PinRoles::device() const { return debuggableChip(chips_()); }

void PinRoles::start()
{
    const int d = device();
    if (d < 0 || on_ || busy_)
        return;
    busy_ = true;
    device_ = d;
    message_.clear();
    steps_.clear();
    emit changed();
    worker_.post([this, d, job = ++job_] {
        const auto answer = [this, job](std::function<void()> f) {
            runIn(this, [this, job, f = std::move(f)] {
                if (job != job_)
                    return;
                f();
                emit changed();
            });
        };
        PinUses first;
        try {
            Chain *c = worker_.chain();
            if (!c)
                throw DebugError("no chain detected");
            if (c->driving())
                throw DebugError(tr("Ein Chip treibt seine Pins (EXTEST), zuerst wieder auf Beobachten stellen").toStdString());
            if (readStm32F1(*c, size_t(d)).readProtected())
                throw DebugError(tr("Der Ausleseschutz (RDP) ist aktiv. Das Gerät jetzt aus- und einschalten, sonst kann sein Programm hängen bleiben.").toStdString());
            ArmDebug debug(*c, size_t(d) - 1);
            first = readPinUses(debug);
        } catch (const std::exception &e) {
            answer([this, text = QString::fromUtf8(e.what())] {
                busy_ = false;
                message_ = text;
            });
            return;
        }
        answer([this, first] {
            busy_ = false;
            on_ = true;
            add(0, first);
        });
        using Clock = std::chrono::steady_clock;
        worker_.setBetween([this, d, answer, last = first, next = Clock::time_point(), quick = Clock::time_point()](Chain &chain, double t, bool fresh) mutable {
            const auto start = Clock::now();
            if (fresh) // the board has just been switched on: look as often as possible
                quick = start + std::chrono::seconds(3), next = start;
            if (start < next)
                return;
            try {
                ArmDebug debug(chain, size_t(d) - 1);
                PinUses now = readPinUses(debug);
                if (now != last) {
                    last = now;
                    answer([this, t, now = std::move(now)] { add(t, now); });
                }
            } catch (const DebugError &) {
                // Without power, or in the middle of a reset. The next sample tells.
            }
            const auto end = Clock::now();
            next = end + (end < quick ? (end - start) / 2 : std::max<Clock::duration>((end - start) * 9, std::chrono::milliseconds(250)));
        });
    });
}

void PinRoles::stop()
{
    ++job_;
    worker_.post([this] { worker_.setBetween({}); });
    on_ = busy_ = false;
    steps_.clear();
    message_.clear();
    device_ = -1;
    emit changed();
}

void PinRoles::cleared()
{
    if (steps_.empty())
        return;
    steps_ = {{0, std::move(steps_.back().uses)}};
    emit changed();
}

void PinRoles::add(double time, PinUses uses)
{
    while (!steps_.empty() && steps_.back().time > time) // from before the recording was cleared
        steps_.pop_back();
    if (steps_.size() >= 1000) // a program that switches all the time
        steps_.erase(steps_.begin() + 1);
    steps_.push_back({time, std::move(uses)});
}

static const PinUse *find(const PinUses &uses, const std::string &port)
{
    const auto it = uses.find(gpioName(port));
    return it == uses.end() ? nullptr : &it->second;
}

const PinUse *PinRoles::at(int device, const std::string &port, double time) const
{
    if (steps_.empty() || device != device_)
        return nullptr;
    size_t i = steps_.size() - 1;
    while (time >= 0 && i > 0 && steps_[i].time > time)
        --i;
    return find(steps_[i].uses, port);
}

std::vector<std::pair<double, PinUse>> PinRoles::history(int device, const std::string &port) const
{
    std::vector<std::pair<double, PinUse>> out;
    if (device == device_)
        for (const Step &s : steps_)
            if (const PinUse *u = find(s.uses, port); u && (out.empty() || !(out.back().second == *u)))
                out.emplace_back(s.time, *u);
    return out;
}

QString PinRoles::text(const PinUse &u)
{
    switch (u.kind) {
    case PinUse::NoClock: return tr("Port aus");
    case PinUse::Reset: return tr("Eingang offen");
    case PinUse::PullUp: return tr("Eingang ↑");
    case PinUse::PullDown: return tr("Eingang ↓");
    case PinUse::Output: return tr("Ausgang");
    case PinUse::OpenDrain: return tr("Ausgang OD");
    case PinUse::Off: return tr("aus");
    case PinUse::Analog: return tr("analog");
    case PinUse::Idle: return tr("Funktion aus");
    case PinUse::Function: return QString::fromStdString(u.function);
    }
    return {};
}

QString PinRoles::detail(const PinUse &u)
{
    switch (u.kind) {
    case PinUse::NoClock: return tr("Port ohne Takt, abgeschaltet");
    case PinUse::Reset: return tr("Eingang ohne Pull-up, wie nach dem Reset: unbenutzt oder absichtlich so");
    case PinUse::PullUp: return tr("Eingang mit Pull-up");
    case PinUse::PullDown: return tr("Eingang mit Pull-down");
    case PinUse::OpenDrain: return tr("Ausgang, Open-Drain");
    case PinUse::Off: return tr("abgeschaltet (analog, kein Wandler aktiv)");
    case PinUse::Idle: return tr("für eine Funktion eingerichtet, die ausgeschaltet ist");
    default: return text(u);
    }
}
