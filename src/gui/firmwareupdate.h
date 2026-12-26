// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "firmware.h"

#include <QObject>
#include <QUrl>
#include <QVariant>

#include <functional>
#include <optional>
#include <thread>

// Puts new firmware on a JTAGulator, a ChipWhisperer Husky or a Raspberry Pi Pico. It cannot be
// cancelled, as the device would be left without firmware.
class FirmwareUpdate : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList devices READ devices NOTIFY changed) // maps with kind, name, info, port, serial, fits
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool done READ done NOTIFY changed) // the last update went well
    Q_PROPERTY(bool trial READ trial NOTIFY changed) // the last or running one only loads the RAM
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(int step READ step NOTIFY changed) // FirmwareStep, -1: none
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString fileName READ fileName NOTIFY changed)
    Q_PROPERTY(QString fileInfo READ fileInfo NOTIFY changed)
    Q_PROPERTY(QString fileKind READ fileKind NOTIFY changed) // jtagulator, husky, pico, or empty if unusable
public:
    using Writer = std::function<void(const QVariantMap &device, const properprobe::FirmwareFile &, const properprobe::FirmwareProgress &, bool trialOnly)>;
    explicit FirmwareUpdate(QObject *parent = nullptr);
    ~FirmwareUpdate() override;
    void setWriter(Writer w) { write_ = std::move(w); } // for tests

    QVariantList devices() const { return devices_; }
    bool busy() const { return busy_; }
    bool done() const { return done_; }
    bool trial() const { return trial_; }
    double progress() const { return progress_; }
    int step() const { return step_; }
    QString message() const { return message_; }
    QString fileName() const { return fileName_; }
    QString fileInfo() const { return fileInfo_; }
    QString fileKind() const;

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void openFile(const QUrl &file);
    Q_INVOKABLE void start(const QVariantMap &device, bool trialOnly = false); // trial: JTAGulator only

signals:
    void changed();

private:
    void later(std::function<void()> f); // in the thread of this object
    static QString problem(const std::exception &e);

    Writer write_;
    std::thread thread_;
    QVariantList devices_;
    std::optional<properprobe::FirmwareFile> file_;
    bool busy_ = false, done_ = false, trial_ = false;
    double progress_ = 0;
    int step_ = -1;
    QString message_, fileName_, fileInfo_;
};
