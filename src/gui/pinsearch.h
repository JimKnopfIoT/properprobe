// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "bluetag.h"

#include <QObject>
#include <QVariant>

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

// Looks for the JTAG, SWD or UART pins of an unknown board with a JTAGulator or a
// Raspberry Pi Pico with blueTag, in a thread
// of its own. The board does not need to be connected to another adapter.
class PinSearch : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList ports READ ports NOTIFY changed) // maps with path, name and kind: jtagulator, bluetag
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool done READ done NOTIFY changed) // a search has ended, whether it found something or not
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QString step READ step NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed) // what went wrong
    Q_PROPERTY(QString firmware READ firmware NOTIFY changed)
    Q_PROPERTY(QString kind READ kind NOTIFY changed) // of the last search: jtag, bypass, swd, uart
    Q_PROPERTY(bool terminal READ terminal NOTIFY changed) // the board can be talked to over UART
    Q_PROPERTY(QVariantList results READ results NOTIFY changed)
public:
    using Opener = std::function<std::unique_ptr<properprobe::SerialLine>(const QString &path)>;
    explicit PinSearch(QObject *parent = nullptr);
    ~PinSearch() override;
    void setOpener(Opener o) { open_ = std::move(o); } // for tests

    QVariantList ports() const { return ports_; }
    bool busy() const { return busy_; }
    bool done() const { return done_; }
    double progress() const { return progress_; }
    QString step() const { return step_; }
    QString message() const { return message_; }
    QString firmware() const { return firmware_; }
    bool terminal() const { return terminal_; }
    QString kind() const { return kind_; }
    QVariantList results() const { return results_; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void start(const QString &path, double volts, int first, int last, const QString &kind = "jtag");
    Q_INVOKABLE QString bypassTime(int first, int last) const;
    Q_INVOKABLE void cancel() { stop_ = true; }
    // Talks to the board over the pins of a UART result until cancel().
    Q_INVOKABLE void openTerminal(int result);
    Q_INVOKABLE void send(const QString &text);
    Q_INVOKABLE bool isBlueTag(const QString &path) const { return path.contains("ttyACM"); }
    // For Session::openAdapter(), to go on with the pins of a JTAG result.
    Q_INVOKABLE QString adapter() const { return isBlueTag(path_) ? "bluetag" : "jtagulator"; }
    Q_INVOKABLE QString address(int result) const;

signals:
    void changed();
    void received(const QString &text);

private:
    using Progress = std::function<std::function<bool(double)>(const QString &)>;
    QVariantList searchJtag(properprobe::Jtagulator &j, int first, int last, bool bypass, const Progress &step);
    QVariantList searchSwd(properprobe::Jtagulator &j, int first, int last, const Progress &step);
    QVariantList searchUart(properprobe::UartFinder &j, int first, int last, const Progress &step);
    QVariantList searchBlueTag(properprobe::BlueTag &b, int channels, bool swd, const Progress &step);
    void run(const QString &path, double volts, std::function<void(properprobe::Jtagulator &)> job);
    void run(const QString &path, const QString &step, std::function<void()> job);
    void later(std::function<void()> f); // in the thread of this object
    void show(const QString &step, double progress);
    static QString problem(const std::string &s);

    Opener open_;
    std::thread thread_;
    std::atomic<bool> stop_ = false;
    QVariantList ports_, results_;
    bool busy_ = false, done_ = false, terminal_ = false;
    double progress_ = 0, volts_ = 0;
    QString path_;
    std::mutex sending_;
    std::string toSend_;
    QString kind_ = "jtag", step_, message_, firmware_;
};
