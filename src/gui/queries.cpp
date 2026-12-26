// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "queries.h"

#include "armdebug.h"

#include <QFile>

#include <utility>

using namespace properprobe;

static QString hex(uint32_t v) { return "0x" + QString("%1").arg(v, 8, 16, QChar('0')).toUpper(); }

Queries::Queries(Worker &worker, std::function<std::vector<Device>()> chips) : worker_(worker), chips_(std::move(chips))
{
    connect(this, &Queries::checked, this, &Queries::onChecked);
    connect(this, &Queries::received, this, &Queries::onReceived);
}

int debuggableChip(const std::vector<Device> &chips)
{
    for (size_t i = 0; i < chips.size(); ++i)
        if (stm32F1DebugPort(chips, i) >= 0 && chips[i].irLength > 0)
            return int(i);
    return -1;
}

// The memory of an STM32F1. Without `asked` the sizes and the protection of the
// chip are not known yet.
static QVariantList memoryMap(uint32_t type, bool asked, int flashKb, int ramKb, bool locked)
{
    QVariantList l;
    const auto region = [&](const QString &name, uint32_t start, int size, bool readable, const QString &note) {
        l << QVariantMap{{"name", name}, {"start", hex(start)}, {"address", start}, {"size", size}, {"readable", readable}, {"known", asked}, {"note", note}};
    };
    const QString unknown = asked ? Queries::tr("Größe unbekannt") : Queries::tr("Größe wird beim ersten Lesen abgefragt");
    region(Queries::tr("Flash (Programm)"), 0x08000000, flashKb * 1024, !asked || (flashKb && !locked),
           locked ? Queries::tr("durch den Ausleseschutz gesperrt") : flashKb ? QString() : unknown);
    if (type == 0x412 || type == 0x410 || type == 0x414) // elsewhere in the other lines
        region(Queries::tr("Systemspeicher (Bootloader)"), 0x1ffff000, 2048, true, {});
    region(Queries::tr("Options-Bytes"), 0x1ffff800, 16, true, {});
    region(Queries::tr("RAM"), 0x20000000, ramKb * 1024, !asked || ramKb > 0, ramKb ? Queries::tr("ändert sich während des Lesens") : unknown);
    region(Queries::tr("Peripherie"), 0x40000000, 0, false, Queries::tr("wird nicht gelesen, das könnte den Betrieb stören"));
    region(Queries::tr("Prozessor und Debug"), 0xe0000000, 0, false, Queries::tr("wird nicht gelesen"));
    return l;
}

QVariantList Queries::regions() const
{
    if (!regions_.isEmpty())
        return regions_;
    const std::vector<Device> chips = chips_();
    const int d = debuggableChip(chips);
    if (d < 0)
        return {};
    return memoryMap(chips[size_t(d)].idcode.value_or(0) >> 12 & 0xfff, false, 0, 0, false);
}

int Queries::device() const { return debuggableChip(chips_()); }

void Queries::reset()
{
    ++job_;
    busy_ = false;
    message_.clear();
    protection_ = "unknown";
    dumpName_.clear();
    facts_.clear();
    regions_.clear();
    data_.clear();
    size_ = 0;
    wanted_ = 0;
    emit changed();
}

void Queries::check()
{
    const int d = device();
    if (d < 0 || busy_)
        return;
    reset();
    busy_ = true;
    emit changed();
    worker_.post([this, d, job = job_] {
        QVariantMap r;
        try {
            if (!worker_.chain())
                throw DebugError("no chain detected");
            if (worker_.chain()->driving())
                throw DebugError(tr("Ein Chip treibt seine Pins (EXTEST), zuerst wieder auf Beobachten stellen").toStdString());
            const Stm32F1Info i = readStm32F1(*worker_.chain(), size_t(d));
            r = {{"id", i.deviceId}, {"options", i.options}, {"locked", i.readProtected()}, {"error", i.optionError()},
                 {"write", i.writeProtection}, {"flash", i.flashKb}, {"ram", i.ramKb}};
        } catch (const std::exception &e) {
            r = {{"failed", QString::fromUtf8(e.what())}};
        }
        emit checked(job, r);
    });
}

void Queries::onChecked(int job, const QVariantMap &r)
{
    if (job != job_)
        return;
    busy_ = false;
    if (r.contains("failed")) {
        message_ = tr("Abfrage fehlgeschlagen: %1").arg(r["failed"].toString());
        emit changed();
        return;
    }
    const bool locked = r["locked"].toBool();
    protection_ = locked ? "on" : "off";
    const int flash = r["flash"].toInt(), ram = r["ram"].toInt();
    const uint32_t id = r["id"].toUInt(), write = r["write"].toUInt();
    const auto fact = [&](const QString &name, const QString &value) { facts_ << QVariant(QVariantList{name, value}); };
    fact(tr("Chip-Typ (DBGMCU_IDCODE)"), hex(id));
    fact(tr("Options-Register (FLASH_OBR)"), hex(r["options"].toUInt()));
    fact(tr("Schreibschutz"), write == 0xffffffff ? tr("aus") : tr("aktiv für Teile des Flash (%1)").arg(hex(write)));
    if (r["error"].toBool())
        fact(tr("Options-Bytes"), tr("fehlerhaft"));
    regions_ = memoryMap(id & 0xfff, true, flash, ram, locked);
    emit changed();
    if (const uint32_t wanted = std::exchange(wanted_, 0))
        for (int i = 0; i < regions_.size(); ++i)
            if (regions_[i].toMap()["address"].toUInt() == wanted)
                dump(i);
}

void Queries::dump(int i)
{
    const QVariantList all = regions();
    if (busy_ || i < 0 || i >= all.size() || device() < 0)
        return;
    const QVariantMap r = all[i].toMap();
    if (!r["readable"].toBool())
        return;
    if (!r["known"].toBool()) {
        check();
        wanted_ = r["address"].toUInt();
        return;
    }
    ++job_;
    busy_ = true;
    message_.clear();
    data_.clear();
    dumpName_ = r["name"].toString();
    start_ = r["address"].toUInt();
    size_ = r["size"].toInt();
    emit changed();
    readNext();
}

void Queries::readNext()
{
    const int d = device();
    const uint32_t at = start_ + uint32_t(data_.size());
    const size_t words = size_t(std::min(4096, size_ - int(data_.size()))) / 4;
    worker_.post([this, d, at, words, job = job_] {
        QByteArray out;
        QString error;
        try {
            if (!worker_.chain() || d < 1)
                throw DebugError("no chain detected");
            if (worker_.chain()->driving())
                throw DebugError(tr("Ein Chip treibt seine Pins (EXTEST), zuerst wieder auf Beobachten stellen").toStdString());
            ArmDebug debug(*worker_.chain(), size_t(d) - 1);
            for (uint32_t w : debug.read(at, words))
                for (int k = 0; k < 4; ++k)
                    out.append(char(w >> (8 * k)));
        } catch (const std::exception &e) {
            error = QString::fromUtf8(e.what());
        }
        emit received(job, out, error);
    });
}

void Queries::onReceived(int job, const QByteArray &data, const QString &error)
{
    if (job != job_)
        return;
    if (!error.isEmpty())
        message_ = tr("Lesen abgebrochen: %1").arg(error);
    data_ += data;
    if (error.isEmpty() && data_.size() < size_)
        readNext();
    else
        busy_ = false;
    emit changed();
}

void Queries::cancel()
{
    ++job_;
    busy_ = false;
    emit changed();
}

QString Queries::row(int i) const
{
    const QByteArray b = data_.mid(i * 16, 16);
    if (b.isEmpty())
        return {};
    QString s = hex(start_ + uint32_t(i) * 16).mid(2) + "  ", text;
    for (int k = 0; k < 16; ++k) {
        s += k < b.size() ? QString("%1 ").arg(uint8_t(b[k]), 2, 16, QChar('0')).toUpper() : QString("   ");
        if (k == 7)
            s += ' ';
        if (k < b.size())
            text += b[k] >= 32 && b[k] < 127 ? QChar(b[k]) : QChar('.');
    }
    return s + " " + text;
}

bool Queries::save(const QUrl &file)
{
    QFile f(file.toLocalFile());
    const bool ok = f.open(QIODevice::WriteOnly) && f.write(data_) == data_.size() && f.flush();
    message_ = ok ? tr("Gespeichert: %1").arg(f.fileName()) : tr("Speichern nicht möglich: %1").arg(f.errorString());
    emit changed();
    return ok;
}
