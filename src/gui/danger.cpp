// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "danger.h"

#include "queries.h"

#include <QFile>
#include <QFileInfo>

#include <algorithm>

using namespace properprobe;

static QString hex(uint32_t v) { return "0x" + QString("%1").arg(v, 8, 16, QChar('0')).toUpper(); }

static QVariantList readRegisters(CoreControl &core)
{
    static const char *const names[]{"R0", "R1", "R2", "R3", "R4", "R5", "R6", "R7", "R8", "R9", "R10", "R11", "R12", "SP", "LR", "PC", "xPSR"};
    QVariantList out;
    for (int i = 0; i < int(std::size(names)); ++i)
        out << QVariant(QVariantList{names[i], hex(core.coreRegister(i))});
    return out;
}

// A protected chip locks its flash as soon as the debug unit is on.
static void refuseProtected(Chain &chain, size_t device)
{
    if (readStm32F1(chain, device).readProtected())
        throw DebugError(Danger::tr("Der Ausleseschutz (RDP) ist aktiv. Das Gerät jetzt aus- und einschalten, sonst kann sein Programm hängen bleiben.").toStdString());
}

Danger::Danger(Worker &worker, std::function<std::vector<Device>()> chips) : worker_(worker), chips_(std::move(chips))
{
    connect(this, &Danger::finished, this, &Danger::onFinished);
    connect(this, &Danger::advanced, this, [this](int job, double p) {
        if (job == job_) {
            progress_ = p;
            emit changed();
        }
    });
    timer_.setInterval(1000);
    connect(&timer_, &QTimer::timeout, this, &Danger::poll);
}

int Danger::device() const { return debuggableChip(chips_()); }

QString Danger::stateName() const
{
    return state_ == "halted" ? tr("Prozessor steht") : state_ == "ram" ? tr("Programm im RAM") : state_ == "ramHalted" ? tr("RAM-Programm steht")
         : state_ == "crashed" ? tr("Abgestürzt") : state_ == "off" ? tr("Originalprogramm") : tr("Nicht geprüft");
}

void Danger::setUnlocked(bool on)
{
    // Locking must not hide a halted processor.
    if (on == unlocked_ || (!on && active()))
        return;
    unlocked_ = on;
    emit changed();
    if (on && state_ == "unknown" && ready())
        probe();
}

// A program in RAM goes on when the adapter is disconnected.
void Danger::probe()
{
    run([](Chain &chain, size_t d, const QString &, QVariantList &registers) {
        refuseProtected(chain, d);
        const Running now = whatRuns(chain, d);
        if (!now.fromRam && !now.halted && !now.lockup)
            return QString("off");
        CoreControl core(chain, d - 1);
        core.status(); // forgets older resets
        if (now.halted)
            registers = readRegisters(core);
        else
            core.resume(); // under control again, to notice a reset
        return QString(now.lockup ? "crashed" : now.fromRam ? now.halted ? "ramHalted" : "ram" : "halted");
    });
}

void Danger::disconnected()
{
    ++job_;
    timer_.stop();
    unlocked_ = busy_ = polling_ = false;
    message_.clear();
    state_ = "unknown";
    registers_.clear();
    worker_.post([this] { chipState_ = "unknown"; });
    emit changed();
}

// `task` returns the new state. A quiet one does not block the buttons.
void Danger::run(Task task, bool quiet)
{
    const int d = device();
    ++job_;
    progress_ = 0;
    polling_ = quiet;
    if (!quiet) {
        busy_ = true;
        message_.clear();
        emit changed();
    }
    worker_.post([this, d, task = std::move(task), job = job_] {
        QVariantList registers;
        QString error;
        bool touched = false;
        const size_t port = size_t(std::max(d, 1)) - 1;
        try {
            Chain *c = worker_.chain();
            if (!c || d < 1)
                throw DebugError("no chain detected");
            if (c->driving())
                throw DebugError(tr("Ein Chip treibt seine Pins (EXTEST), zuerst wieder auf Beobachten stellen").toStdString());
            // Whatever happens next: never leave a halted processor behind.
            worker_.setFarewell([port](Chain &chain) { CoreControl(chain, port).letGo(); });
            touched = true;
            chipState_ = task(*c, size_t(d), chipState_, registers);
        } catch (const ImageError &e) {
            error = imageProblem(e);
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        if (touched && !error.isEmpty()) {
            try { // what does the chip do now?
                CoreControl core(*worker_.chain(), port);
                if (!core.status().debug) {
                    core.letGo();
                    if (chipState_ != "unknown")
                        chipState_ = "off";
                }
            } catch (const std::exception &) {
                // still unknown
            }
        }
        if (touched && error.isEmpty() && chipState_ == "off")
            worker_.setFarewell(nullptr);
        emit finished(job, chipState_, registers, error);
    });
}

void Danger::onFinished(int job, const QString &state, const QVariantList &registers, const QString &error)
{
    if (job != job_)
        return;
    const QString before = state_;
    const bool quiet = polling_;
    busy_ = polling_ = false;
    state_ = state;
    if (state != before || !quiet)
        registers_ = registers;
    if (!error.isEmpty())
        message_ = tr("Nicht möglich: %1").arg(error);
    else if (quiet && state == "off" && before != "off")
        message_ = tr("Der Chip wurde neu gestartet, das Originalprogramm läuft wieder.");
    if (active())
        timer_.start();
    else
        timer_.stop();
    emit changed();
}

void Danger::halt()
{
    if (!ready() || (active() && state_ != "ram"))
        return;
    run([](Chain &chain, size_t d, const QString &state, QVariantList &registers) {
        if (state != "ram")
            refuseProtected(chain, d);
        CoreControl core(chain, d - 1);
        core.status(); // forgets older resets
        core.halt();
        registers = readRegisters(core);
        return QString(state.startsWith("ram") ? "ramHalted" : "halted");
    });
}

void Danger::resume()
{
    if (!ready() || (state_ != "halted" && state_ != "ramHalted"))
        return;
    run([](Chain &chain, size_t d, const QString &state, QVariantList &) {
        const bool ram = state.startsWith("ram");
        CoreControl core(chain, d - 1);
        if (ram)
            core.resume();
        else
            core.letGo();
        return QString(ram ? "ram" : "off");
    });
}

void Danger::restart()
{
    if (!ready())
        return;
    run([](Chain &chain, size_t d, const QString &state, QVariantList &) {
        if (state == "off" || state == "unknown")
            refuseProtected(chain, d);
        CoreControl(chain, d - 1).restart();
        return QString("off");
    });
}

QString Danger::imageProblem(const ImageError &e)
{
    switch (e.kind) {
    case ImageError::Flash:
        return tr("Dieses Programm ist für den Flash gebaut. Für das RAM muss es mit der Startadresse 0x20000000 gebaut werden.");
    case ImageError::Elsewhere:
        return tr("Das Programm braucht Speicher außerhalb des RAM.");
    case ImageError::Vectors:
        return tr("Am Anfang steht keine gültige Vektortabelle mit Stack und Startadresse im RAM.");
    case ImageError::TooLarge:
        return tr("Das Programm passt nicht in das RAM dieses Chips.");
    case ImageError::Damaged:
        break;
    }
    return tr("Die Datei ist keine lesbare ELF-, HEX- oder BIN-Datei.");
}

void Danger::openFile(const QUrl &file)
{
    if (busy_)
        return;
    QFile f(file.toLocalFile());
    fileName_ = QFileInfo(f).fileName();
    image_ = {};
    if (!f.open(QIODevice::ReadOnly)) {
        fileInfo_ = f.errorString();
    } else if (f.size() > 64 * 1024 * 1024) { // an ELF file with debug information is far smaller
        fileInfo_ = imageProblem(ImageError(ImageError::TooLarge, ""));
    } else {
        const QByteArray data = f.readAll();
        try {
            image_ = parseRamImage(std::vector<uint8_t>(data.begin(), data.end()));
            fileInfo_ = tr("%1, %2 Byte ab %3, Start bei %4, Stack ab %5")
                            .arg(QString::fromStdString(image_.format)).arg(image_.size())
                            .arg(hex(image_.base), hex(image_.entry() & ~1u), hex(image_.stack()));
        } catch (const ImageError &e) {
            fileInfo_ = imageProblem(e);
        }
    }
    emit changed();
}

void Danger::runFile()
{
    if (!ready() || !fileUsable())
        return;
    run([this, image = image_, job = job_ + 1](Chain &chain, size_t d, const QString &, QVariantList &registers) {
        refuseProtected(chain, d);
        runFromRam(chain, d, image, [&](double p) { emit advanced(job, p); });
        CoreControl core(chain, d - 1);
        const auto s = core.status();
        if (s.halted)
            registers = readRegisters(core);
        return QString(s.lockup ? "crashed" : s.halted ? "ramHalted" : "ram");
    });
}

// Notices breakpoints, crashes, resets and power cycles.
void Danger::poll()
{
    if (busy_ || polling_ || !active())
        return;
    run([](Chain &chain, size_t d, const QString &state, QVariantList &registers) {
        if (state == "off" || state == "unknown")
            return state;
        CoreControl core(chain, d - 1);
        const auto s = core.status();
        if (!s.debug || s.wasReset) {
            if (s.debug)
                core.letGo();
            return QString("off");
        }
        const bool ram = state != "halted";
        const QString now = s.lockup ? "crashed" : s.halted ? (ram ? "ramHalted" : "halted") : ram ? "ram" : "off";
        if (now != state && s.halted)
            registers = readRegisters(core);
        return now;
    }, true);
}
