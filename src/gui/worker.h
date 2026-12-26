// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "survey.h"
#include "trace.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

// Owns adapter and chain. Everything that touches them runs on its thread.
class Worker {
public:
    struct Frame {
        double time;
        bool gap;
        std::vector<properprobe::Bits> boundary;
    };
    struct Update {
        std::vector<Frame> frames; // only frames that differ from the one before
        double time = -1;          // of the last sample, -1 if there was none
        long samples = 0;          // since the last call
        bool running = false;
        bool live = false;
        std::string message; // newest problem, empty if there was none
        std::vector<properprobe::Survey::Finding> findings; // all pins, empty: nothing new
        bool failed = false; // adapter error, sampling has stopped
    };
    using Clock = std::function<void(double)>;

    Worker();
    ~Worker();
    Worker(const Worker &) = delete;
    Worker &operator=(const Worker &) = delete;

    void post(std::function<void()> task);
    void setRunning(bool on);
    properprobe::Trace &trace() { return trace_; } // from every thread
    // Finds out what the moving ones of these pins carry, see Survey.
    void setSurveyPins(std::vector<properprobe::Survey::Pin> pins, double hz);
    void setSurveying(bool on) { surveying_ = on; }
    // Between the samples, watches one cell as fast as the adapter allows.
    // A negative cell ends it and sets TCK back to `hz`.
    void watchLine(size_t device, int cell, double hz);
    properprobe::LineReport lineReport();
    properprobe::Bits lineWindow(); // the latest one
    void restartTime(); // the next sample gets time 0
    Update take();

    // Only for use inside tasks.
    void open(std::unique_ptr<properprobe::Transport> t);
    void close();
    properprobe::Chain *chain() { return chain_.get(); }
    // Runs once before the chain is closed, to leave the chip in order.
    void setFarewell(std::function<void(properprobe::Chain &)> f) { farewell_ = std::move(f); }
    // Called after a good sample with its time; the flag: the first one after a gap.
    using Between = std::function<void(properprobe::Chain &, double, bool)>;
    void setBetween(Between b) { between_ = std::move(b); }
    // Called before every sample with the time; also limits the sample rate.
    void setDemoClock(Clock c) { demoClock_ = std::move(c); }
    void forgetLast() { last_.clear(); }

private:
    void loop();
    void step();
    void watch();

    properprobe::Trace trace_;
    std::unique_ptr<properprobe::Transport> transport_;
    std::unique_ptr<properprobe::Chain> chain_;
    Clock demoClock_;
    Between between_;
    std::function<void(properprobe::Chain &)> farewell_;
    std::vector<properprobe::Bits> last_;
    properprobe::Survey survey_;
    std::atomic<bool> surveying_ = true;
    size_t lineDevice_ = 0;
    int lineCell_ = -1;
    double lineStep_ = 0; // seconds between two samples, 0: not measured yet
    double lineHz_ = 0; // TCK while watching a line, 0: not set, -1: not possible
    bool inGap_ = false;

    std::mutex m_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> tasks_;
    Update update_;
    properprobe::LineAnalyzer line_;
    bool running_ = false, quit_ = false, restart_ = true;
    std::chrono::steady_clock::time_point start_;
    std::thread thread_;
};
