// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "worker.h"

#include <algorithm>

using namespace properprobe;
using namespace std::chrono_literals;

Worker::Worker() : start_(std::chrono::steady_clock::now()), thread_([this] { loop(); }) {}

Worker::~Worker()
{
    {
        std::lock_guard lk(m_);
        quit_ = true;
    }
    cv_.notify_all();
    thread_.join();
}

void Worker::post(std::function<void()> task)
{
    {
        std::lock_guard lk(m_);
        tasks_.push_back(std::move(task));
    }
    cv_.notify_all();
}

void Worker::setRunning(bool on)
{
    {
        std::lock_guard lk(m_);
        if (running_ == on)
            return;
        running_ = on;
        if (!on && update_.time >= 0) // pausing leaves a gap
            update_.frames.push_back({update_.time, true, {}});
    }
    post([this] { last_.clear(); });
}

void Worker::setSurveyPins(std::vector<Survey::Pin> pins, double hz)
{
    post([this, pins = std::move(pins), hz] { survey_.setPins(pins, hz); });
}

void Worker::watchLine(size_t device, int cell, double hz)
{
    post([=, this] {
        {
            std::lock_guard lk(m_);
            line_.clear();
        }
        lineDevice_ = device;
        lineCell_ = cell;
        lineStep_ = 0;
        if (cell < 0 && lineHz_ != 0 && chain_) {
            try {
                chain_->setSpeed(hz);
            } catch (const std::exception &) {
                // the next sample reports the problem
            }
            lineHz_ = 0;
        }
    });
}

LineReport Worker::lineReport()
{
    LineAnalyzer copy; // the analysis must not hold up the sampling
    {
        std::lock_guard lk(m_);
        copy = line_;
    }
    return copy.report();
}

Bits Worker::lineWindow()
{
    std::lock_guard lk(m_);
    return line_.windows().empty() ? Bits() : line_.windows().back();
}

// One burst at the fastest TCK that the adapter keeps up without pauses and
// at which the chain still answers correctly.
void Worker::watch()
{
    static constexpr double Window = 0.016; // seconds
    if (lineHz_ == 0) {
        lineHz_ = -1;
        if (const double hz = chain_->findBurstSpeed(); hz > 0)
            lineHz_ = hz;
    }
    if (lineHz_ <= 0)
        return;
    const int clocks = int(lineHz_ * Window);
    if (lineStep_ <= 0)
        lineStep_ = chain_->burstStep(lineDevice_, lineCell_, clocks, lineHz_);
    const Burst b = chain_->burst(lineDevice_, lineCell_, clocks);
    std::lock_guard lk(m_);
    line_.add(b.levels, lineStep_);
}

void Worker::restartTime()
{
    std::lock_guard lk(m_);
    restart_ = true;
    update_.frames.clear();
    update_.time = -1;
    tasks_.push_back([this] { last_.clear(); });
}

Worker::Update Worker::take()
{
    std::lock_guard lk(m_);
    Update u = std::move(update_);
    u.running = running_;
    update_ = {};
    update_.time = u.time;
    update_.live = u.live;
    return u;
}

void Worker::open(std::unique_ptr<Transport> t)
{
    close();
    trace_.clear();
    const auto start = std::chrono::steady_clock::now();
    transport_ = std::make_unique<TracingTransport>(std::move(t), trace_, [start] {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    });
    chain_ = std::make_unique<Chain>(*transport_);
}

void Worker::close()
{
    if (chain_ && chain_->driving()) {
        try {
            chain_->release(); // never leave pins driven behind
        } catch (const std::exception &) {
        }
    }
    if (chain_ && farewell_) {
        try {
            farewell_(*chain_);
        } catch (const std::exception &) {
            // the adapter is gone, or the chip has no power
        }
    }
    farewell_ = nullptr;
    between_ = nullptr;
    chain_.reset(); // refers to the transport
    transport_.reset();
    demoClock_ = nullptr;
    last_.clear();
    inGap_ = false;
    survey_.adapterChanged();
    lineHz_ = 0; // a new adapter starts with its own speed
}

void Worker::loop()
{
    std::unique_lock lk(m_);
    while (!quit_) {
        if (!tasks_.empty()) {
            auto task = std::move(tasks_.front());
            tasks_.pop_front();
            lk.unlock();
            task();
            lk.lock();
        } else if (running_) {
            lk.unlock();
            step();
            lk.lock();
            if (demoClock_ && !quit_ && tasks_.empty())
                cv_.wait_for(lk, 4ms);
            else if (inGap_ && !quit_ && tasks_.empty())
                cv_.wait_for(lk, 50ms); // no target: ask again, but not at full speed
        } else {
            cv_.wait(lk);
        }
    }
    lk.unlock();
    close();
}

void Worker::step()
{
    double t;
    {
        std::lock_guard lk(m_);
        if (restart_) {
            start_ = std::chrono::steady_clock::now();
            restart_ = false;
        }
        t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
    }
    Sample s;
    bool failed = false;
    if (!chain_) {
        s.message = "no chain detected";
        failed = true;
    } else {
        try {
            if (demoClock_)
                demoClock_(t);
            s = chain_->sample();
            // Bursts would overwrite the data of driven pins.
            const bool quick = s.status == SampleStatus::Ok && !chain_->driving();
            if (lineCell_ >= 0 && quick)
                watch();
            if (between_ && lineCell_ < 0 && quick)
                between_(*chain_, t, inGap_);
            if (lineCell_ < 0 && surveying_ && quick) {
                survey_.feed(s.boundary);
                if (survey_.step(*chain_)) {
                    std::lock_guard lk(m_);
                    update_.findings = survey_.findings();
                }
            }
        } catch (const std::exception &e) {
            s.message = e.what();
            failed = true;
        }
    }

    const bool ok = !failed && s.status == SampleStatus::Ok;
    std::lock_guard lk(m_);
    if (restart_ || (!running_ && !failed))
        return; // recording was cleared or stopped meanwhile
    update_.time = t;
    update_.live = ok;
    if (ok) {
        ++update_.samples;
        if (s.boundary != last_) {
            last_ = s.boundary;
            update_.frames.push_back({t, false, std::move(s.boundary)});
        }
    } else {
        update_.message = s.message;
        if (!inGap_)
            update_.frames.push_back({t, true, {}});
        last_.clear();
    }
    inGap_ = !ok;
    if (failed) {
        running_ = false;
        update_.failed = true;
    }
}
