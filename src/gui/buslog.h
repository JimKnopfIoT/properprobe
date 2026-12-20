// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "worker.h"

#include <QObject>
#include <QUrl>
#include <QVariant>

// Records I2C traffic, if wanted from the moment the board is switched on.
class BusLog : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY changed) // idle, off (waits for power off), on, recording
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed) // time, address, action, hex, text
public:
    // Device and cell of a pin
    using Resolver = std::function<properprobe::Survey::Pin(int)>;
    BusLog(Worker &worker, Resolver resolver);
    QString state() const { return state_; }
    QString message() const { return message_; }
    QVariantList rows() const { return rows_; }
    void reset(); // other chips

    Q_INVOKABLE void start(int scl, int sda, bool atPowerOn, double seconds, double hz);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE bool save(const QUrl &file);

signals:
    void changed();
    void progress(int job, QString state); // from the worker's thread
    void finished(int job, QVariantMap result);

private:
    void record(int job, properprobe::Survey::Pin scl, properprobe::Survey::Pin sda, bool atPowerOn, double seconds,
                double hz);
    void onFinished(int job, const QVariantMap &r);

    Worker &worker_;
    Resolver resolver_;
    QString state_ = "idle", message_;
    QVariantList rows_;
    std::atomic<int> job_{0}; // a running recording ends when this changes
};
