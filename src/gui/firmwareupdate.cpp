// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "firmwareupdate.h"

#include "bluetag.h"
#include "compat.h"
#include "jtagulator.h"

#include <QFile>
#include <QFileInfo>

#include <utility>

using namespace properprobe;

FirmwareUpdate::FirmwareUpdate(QObject *parent) : QObject(parent)
{
    write_ = [](const QVariantMap &d, const FirmwareFile &f, const FirmwareProgress &p, bool trialOnly) {
        const std::string port = d["port"].toString().toStdString();
        if (f.device == FirmwareDevice::Husky)
            updateHusky(d["serial"].toString().toStdString(), port, f, p);
        else if (f.device == FirmwareDevice::Pico)
            updatePico(port, f, p);
        else
            updateJtagulator(*openSerialPort(port, 115200), f, p, trialOnly);
    };
}

FirmwareUpdate::~FirmwareUpdate()
{
    if (thread_.joinable()) // to the end, see above
        thread_.join();
}

void FirmwareUpdate::later(std::function<void()> f) { runIn(this, std::move(f)); }

QString FirmwareUpdate::fileKind() const
{
    return !file_ ? QString() : file_->device == FirmwareDevice::Husky ? "husky" : file_->device == FirmwareDevice::Pico ? "pico" : "jtagulator";
}

void FirmwareUpdate::refresh()
{
    if (busy_)
        return;
    devices_.clear();
    for (const auto &p : listSerialPorts(Jtagulator::Vid, Jtagulator::Pid))
        devices_ << QVariantMap{{"kind", "jtagulator"}, {"name", "JTAGulator"}, {"port", QString::fromStdString(p.path)},
                                {"serial", QString::fromStdString(p.serial)}, {"info", QString::fromStdString(p.path.substr(5) + " · " + p.serial)}};
    try {
        for (const HuskyInfo &h : listHuskys())
            devices_ << QVariantMap{{"kind", "husky"}, {"name", "ChipWhisperer Husky"}, {"port", ""}, {"serial", QString::fromStdString(h.serial)},
                                    {"info", h.version.empty() ? tr("lässt sich nicht öffnen") : tr("Firmware %1").arg(QString::fromStdString(h.version))}};
        for (int i = picosInBootLoader(); i > 0; --i)
            devices_ << QVariantMap{{"kind", "pico"}, {"name", "Raspberry Pi Pico"}, {"port", ""}, {"serial", ""}, {"info", tr("wartet im Bootloader")}};
    } catch (const std::exception &e) {
        message_ = problem(e);
    }
    for (const auto &p : listSerialPorts(BlueTag::Vid, BlueTag::Pid))
        devices_ << QVariantMap{{"kind", "pico"}, {"name", "Raspberry Pi Pico"}, {"port", QString::fromStdString(p.path)}, {"serial", ""},
                                {"info", "blueTag · " + QString::fromStdString(p.path.substr(5))}};
    for (const auto &p : listSerialPorts(SambaVid, SambaPid))
        devices_ << QVariantMap{{"kind", "husky"}, {"name", tr("Husky ohne Firmware")}, {"port", QString::fromStdString(p.path)}, {"serial", ""},
                                {"info", tr("wartet im Bootloader, %1").arg(QString::fromStdString(p.path.substr(5)))}};
    emit changed();
}

QString FirmwareUpdate::problem(const std::exception &e)
{
    const auto *f = dynamic_cast<const FirmwareError *>(&e);
    const QString detail = QString::fromUtf8(e.what());
    if (!f)
        return tr("Abgebrochen: %1. Gerät neu anstecken, Geräte neu suchen und noch einmal versuchen.").arg(detail);
    using Kind = FirmwareError::Kind;
    switch (f->kind) {
    case Kind::UnknownFile: return tr("Das ist keine Firmware für JTAGulator, Husky oder Pico (blueTag).");
    case Kind::Damaged: return tr("Die Datei ist beschädigt oder unvollständig.");
    case Kind::OtherChipWhisperer: return tr("Diese Firmware ist für einen anderen ChipWhisperer, nicht für den Husky.");
    case Kind::NoBootLoader: return tr("Der Bootloader meldet sich nicht. Gerät neu anstecken, Geräte neu suchen und noch einmal versuchen.");
    case Kind::WrongChip: return tr("In diesem Gerät steckt nicht der Chip eines Husky. Nichts verändert.");
    case Kind::TrialFailed: return tr("Der Probelauf im RAM ist gescheitert. Die alte Firmware ist noch da.");
    case Kind::Transfer:
    case Kind::Verify: return tr("Nicht vollständig geschrieben (%1). Der Bootloader bleibt erhalten: Gerät neu anstecken, Geräte neu suchen und noch einmal versuchen.").arg(detail);
    case Kind::NotBack: return tr("Geschrieben und geprüft, aber das Gerät meldet sich nicht zurück. Bitte neu anstecken.");
    case Kind::NoDriver: return tr("Dem Kernel fehlt der Treiber cdc_acm für den Bootloader, meist nach einem Kernel-Update ohne Neustart. Nichts verändert.");
    case Kind::NoDevice: return tr("Das Gerät ist nicht angeschlossen oder lässt sich nicht öffnen. Nichts verändert.");
    case Kind::SeveralDevices: return tr("Mehrere Picos warten im Bootloader. Nur einen angesteckt lassen. Nichts verändert.");
    case Kind::NeedsButton: return tr("Diese Firmware startet den Bootloader nicht von selbst. Pico abziehen, BOOTSEL halten, wieder anstecken und Geräte neu suchen. Nichts verändert.");
    }
    return detail;
}

void FirmwareUpdate::openFile(const QUrl &file)
{
    if (busy_)
        return;
    file_.reset();
    done_ = false;
    message_.clear();
    QFile f(file.toLocalFile());
    fileName_ = QFileInfo(f).fileName();
    if (!f.open(QIODevice::ReadOnly)) {
        fileInfo_ = tr("Die Datei lässt sich nicht lesen.");
    } else {
        try {
            file_ = readFirmware(f.read(1 << 20).toStdString()); // real files are far smaller
            fileInfo_ = file_->device == FirmwareDevice::Pico ? tr("Firmware blueTag %1 für den Raspberry Pi Pico").arg(QString::fromStdString(file_->version)).simplified()
                : file_->device == FirmwareDevice::Husky ? tr("Firmware für den Husky, erstellt %1").arg(QString::fromStdString(file_->version))
                                                               : tr("Firmware %1 für den JTAGulator").arg(QString::fromStdString(file_->version));
        } catch (const FirmwareError &e) {
            fileInfo_ = problem(e);
        }
    }
    emit changed();
}

void FirmwareUpdate::start(const QVariantMap &device, bool trialOnly)
{
    if (busy_ || !file_ || device["kind"].toString() != fileKind() || (trialOnly && file_->device != FirmwareDevice::Jtagulator))
        return;
    if (thread_.joinable())
        thread_.join();
    busy_ = true;
    trial_ = trialOnly;
    done_ = false;
    progress_ = 0;
    step_ = -1;
    message_.clear();
    emit changed();
    thread_ = std::thread([this, device, trialOnly, file = *file_] {
        QString error;
        try {
            int shown = -1;
            write_(device, file, [&](FirmwareStep s, double p) {
                const int now = int(s) * 1000 + int(p * 100);
                if (std::exchange(shown, now) == now)
                    return;
                later([this, s, p] {
                    step_ = int(s);
                    progress_ = p;
                    emit changed();
                });
            }, trialOnly);
        } catch (const std::exception &e) {
            error = problem(e);
        }
        later([this, error] {
            busy_ = false;
            done_ = error.isEmpty();
            refresh();
            message_ = error;
            emit changed();
        });
    });
}
