// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "worker.h"

#include <QObject>
#include <QUrl>
#include <QVariant>

// The first STM32F1 whose debug port can be used, or -1.
int debuggableChip(const std::vector<properprobe::Device> &chips);

// Questions to an STM32F1 through its debug port: read protection, memory map
// and memory contents. Only reads.
class Queries : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed) // a suitable chip is connected
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed) // of a dump, 0..1
    Q_PROPERTY(QString message READ message NOTIFY changed)  // newest problem
    Q_PROPERTY(QString protection READ protection NOTIFY changed) // unknown, on, off
    Q_PROPERTY(QVariantList facts READ facts NOTIFY changed)      // pairs of name and value
    Q_PROPERTY(QVariantList regions READ regions NOTIFY changed)  // name, start, size, note, readable, known
    Q_PROPERTY(QString dumpName READ dumpName NOTIFY changed)
    Q_PROPERTY(int dumpRows READ dumpRows NOTIFY changed)
public:
    Queries(Worker &worker, std::function<std::vector<properprobe::Device>()> chips);
    bool available() const { return device() >= 0; }
    bool busy() const { return busy_; }
    double progress() const { return size_ > 0 ? double(data_.size()) / size_ : 0; }
    QString message() const { return message_; }
    QString protection() const { return protection_; }
    QVariantList facts() const { return facts_; }
    // Before the chip was asked: what is the same in all chips of its type.
    QVariantList regions() const;
    QString dumpName() const { return dumpName_; }
    int dumpRows() const { return (data_.size() + 15) / 16; }
    void reset(); // other chips

    // Both switch on the debug port, the first time a warning is due: with read
    // protection the program in the chip may hang.
    Q_INVOKABLE void check();
    Q_INVOKABLE void dump(int region); // checks first if that was not done yet
    Q_INVOKABLE void cancel();
    Q_INVOKABLE QString row(int i) const; // address, 16 bytes, text
    Q_INVOKABLE bool save(const QUrl &file);

signals:
    void changed();
    void checked(int job, QVariantMap result); // from the worker's thread
    void received(int job, QByteArray data, QString error);

private:
    int device() const;
    void onChecked(int job, const QVariantMap &r);
    void onReceived(int job, const QByteArray &data, const QString &error);
    void readNext();

    Worker &worker_;
    std::function<std::vector<properprobe::Device>()> chips_;
    bool busy_ = false;
    int job_ = 0; // answers to older jobs are dropped
    QString message_, protection_ = "unknown", dumpName_;
    QVariantList facts_, regions_;
    QByteArray data_;
    uint32_t start_ = 0, wanted_ = 0; // wanted: to be read after the check
    int size_ = 0;
};
