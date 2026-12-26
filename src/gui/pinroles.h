// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "pinuse.h"
#include "worker.h"

#include <QObject>
#include <QVariant>

// What the firmware of an STM32F1 uses its pins for, and how that changes
// while the board starts. Reads it through the debug port, again and again
// during a recording.
class PinRoles : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed) // a suitable chip is connected
    Q_PROPERTY(bool on READ on NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed) // newest problem
    Q_PROPERTY(int changes READ changes NOTIFY changed)     // how often something was set up differently
public:
    struct Step {
        double time;
        properprobe::PinUses uses;
    };
    PinRoles(Worker &worker, std::function<std::vector<properprobe::Device>()> chips);
    bool available() const { return device() >= 0; }
    bool on() const { return on_; }
    bool busy() const { return busy_; }
    QString message() const { return message_; }
    int changes() const { return std::max(0, int(steps_.size()) - 1); }

    // The chip must not have its read protection switched on: refuses that,
    // but by then its program may hang. Ask before.
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    void cleared(); // the recording starts at 0 again

    // At a time of the recording, < 0: the newest. Null if nothing is known.
    const properprobe::PinUse *at(int device, const std::string &port, double time) const;
    // The uses one after the other, with the time each one began.
    std::vector<std::pair<double, properprobe::PinUse>> history(int device, const std::string &port) const;
    static QString text(const properprobe::PinUse &u);   // short
    static QString detail(const properprobe::PinUse &u); // the same or longer

signals:
    void changed();

private:
    int device() const;
    void add(double time, properprobe::PinUses uses);

    Worker &worker_;
    std::function<std::vector<properprobe::Device>()> chips_;
    bool on_ = false, busy_ = false;
    int job_ = 0; // answers to older jobs are dropped
    int device_ = -1;
    QString message_;
    std::vector<Step> steps_;
};
