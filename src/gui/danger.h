// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "corecontrol.h"
#include "worker.h"

#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QVariant>

// Everything that interferes with an STM32F1: halting its processor and
// running a program from RAM. Does nothing until it is unlocked, which lasts
// until the adapter is disconnected.
class Danger : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed) // a suitable chip is connected
    Q_PROPERTY(bool unlocked READ unlocked WRITE setUnlocked NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed) // unknown, off, halted, ram, ramHalted, crashed
    Q_PROPERTY(QString stateName READ stateName NOTIFY changed)
    Q_PROPERTY(bool active READ active NOTIFY changed) // the original program is known not to run
    Q_PROPERTY(QVariantList registers READ registers NOTIFY changed) // pairs of name and value
    Q_PROPERTY(QString fileName READ fileName NOTIFY changed)
    Q_PROPERTY(QString fileInfo READ fileInfo NOTIFY changed)
    Q_PROPERTY(bool fileUsable READ fileUsable NOTIFY changed)
public:
    Danger(Worker &worker, std::function<std::vector<properprobe::Device>()> chips);
    bool available() const { return device() >= 0; }
    bool unlocked() const { return unlocked_; }
    void setUnlocked(bool on);
    bool busy() const { return busy_; }
    double progress() const { return progress_; }
    QString message() const { return message_; }
    QString state() const { return state_; }
    QString stateName() const;
    bool active() const { return state_ != "off" && state_ != "unknown"; }
    QVariantList registers() const { return registers_; }
    QString fileName() const { return fileName_; }
    QString fileInfo() const { return fileInfo_; }
    bool fileUsable() const { return !image_.words.empty(); }
    void disconnected();

    Q_INVOKABLE void halt();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void restart(); // the original program
    Q_INVOKABLE void openFile(const QUrl &file);
    Q_INVOKABLE void runFile();

signals:
    void changed();
    void finished(int job, QString state, QVariantList registers, QString error); // from the worker's thread
    void advanced(int job, double progress);

private:
    using Task = std::function<QString(properprobe::Chain &, size_t device, const QString &state, QVariantList &registers)>;
    int device() const;
    bool ready() const { return unlocked_ && !busy_ && device() >= 0; }
    void run(Task task, bool quiet = false);
    void probe();
    void onFinished(int job, const QString &state, const QVariantList &registers, const QString &error);
    void poll();
    static QString imageProblem(const properprobe::ImageError &e);

    Worker &worker_;
    std::function<std::vector<properprobe::Device>()> chips_;
    bool unlocked_ = false, busy_ = false, polling_ = false;
    int job_ = 0; // answers to older jobs are dropped
    double progress_ = 0;
    QString message_, state_ = "unknown", fileName_, fileInfo_;
    QString chipState_ = "unknown"; // like state_, but only for the worker's thread
    QVariantList registers_;
    properprobe::RamImage image_;
    QTimer timer_;
};
