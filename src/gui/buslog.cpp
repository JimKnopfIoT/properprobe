// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "buslog.h"

#include <QFile>

#include <algorithm>

using namespace properprobe;

BusLog::BusLog(Worker &worker, Resolver resolver) : worker_(worker), resolver_(std::move(resolver))
{
    connect(this, &BusLog::progress, this, [this](int job, const QString &state) {
        if (job != job_)
            return;
        state_ = state;
        emit changed();
    });
    connect(this, &BusLog::finished, this, &BusLog::onFinished);
}

void BusLog::reset()
{
    cancel();
    rows_.clear();
    message_.clear();
    emit changed();
}

void BusLog::cancel()
{
    ++job_;
    state_ = "idle";
    emit changed();
}

void BusLog::start(int scl, int sda, bool atPowerOn, double seconds, double hz)
{
    const Survey::Pin c = resolver_(scl), d = resolver_(sda);
    if (state_ != "idle" || scl == sda || c.cell < 0 || d.cell < 0)
        return;
    const int job = ++job_;
    rows_.clear();
    message_.clear();
    state_ = atPowerOn ? "off" : "recording";
    emit changed();
    worker_.post([=, this] { record(job, c, d, atPowerOn, seconds, hz); });
}

// Runs in the worker's thread.
void BusLog::record(int job, Survey::Pin scl, Survey::Pin sda, bool atPowerOn, double seconds, double hz)
{
    using Clock = std::chrono::steady_clock;
    const auto since = [](Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); };
    QVariantMap result;
    try {
        if (!worker_.chain())
            throw ChainError("no chain detected");
        Chain &chain = *worker_.chain();
        if (chain.driving())
            throw ChainError(tr("Ein Chip treibt seine Pins (EXTEST), zuerst wieder auf Beobachten stellen").toStdString());
        const auto answers = [&] { return chain.sample().status == SampleStatus::Ok; };
        const std::vector<size_t> cells{chain.position(scl.device, scl.cell), chain.position(sda.device, sda.cell)};
        constexpr double Window = 0.03;
        double burst = 0;
        // Prepared early, as the first messages come soon after power on.
        const auto prepare = [&] {
            if (burst > 0)
                return;
            burst = chain.findBurstSpeed();
            if (burst <= 0)
                throw ChainError("this adapter cannot sample fast enough");
            chain.bursts(cells, int(burst * Window));
        };
        if (!atPowerOn || answers())
            prepare();
        if (atPowerOn) {
            for (int off = 0; off < 20 && job == job_;) {
                off = answers() ? 0 : off + 1;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            emit progress(job, "on");
            while (job == job_ && !answers())
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            emit progress(job, "recording");
            prepare();
        }
        I2cFinder finder;
        QVariantList list;
        double covered = 0, step = 0;
        long edges = 0;
        auto begin = Clock::now();
        while (job == job_ && since(begin) < seconds) {
            // While the supply rises the chip may start twice, then the TAP
            // forgets SAMPLE and the levels would be worthless.
            if (!answers()) {
                if (!atPowerOn)
                    throw ChainError("the chip does not answer");
                std::this_thread::sleep_for(std::chrono::microseconds(500));
                finder = {};
                list.clear();
                covered = 0;
                edges = 0;
                begin = Clock::now();
                continue;
            }
            const double at = since(begin);
            const Bursts b = chain.bursts(cells, int(burst * Window));
            step = b.step;
            covered += double(b.levels[0].size()) * b.step;
            for (size_t i = 1; i < b.levels[0].size(); ++i)
                edges += b.levels[0][i] != b.levels[0][i - 1];
            const size_t before = finder.messages().size();
            finder.add(b.levels[0], b.levels[1]);
            for (size_t m = before; m < finder.messages().size(); ++m) {
                const I2cFinder::Message &x = finder.messages()[m];
                QVariantList bytes;
                for (uint8_t v : x.bytes)
                    bytes << int(v);
                list << QVariantMap{{"time", at + double(x.start) * b.step}, {"bytes", bytes}, {"restart", x.restart},
                                    {"answered", bool(x.acks.front())}};
            }
        }
        chain.setSpeed(hz);
        result = {{"messages", list}, {"found", finder.found()}, {"edges", double(edges)}, {"rate", step > 0 ? 1 / step : 0.0},
                  {"covered", covered / std::max(since(begin), 1e-3)}};
    } catch (const std::exception &e) {
        try {
            if (worker_.chain())
                worker_.chain()->setSpeed(hz);
        } catch (const std::exception &) {
            // the next sample reports the problem
        }
        result = {{"failed", QString::fromUtf8(e.what())}};
    }
    emit finished(job, result);
}

void BusLog::onFinished(int job, const QVariantMap &r)
{
    if (job != job_)
        return;
    state_ = "idle";
    if (r.contains("failed")) {
        message_ = tr("Mitschnitt fehlgeschlagen: %1").arg(r["failed"].toString());
        emit changed();
        return;
    }
    const auto hex = [](int v) { return QString("%1").arg(v, 2, 16, QChar('0')).toUpper(); };
    QList<int> previous; // a write that only sets the place to read from
    for (const QVariant &v : r["messages"].toList()) {
        const QVariantMap m = v.toMap();
        QList<int> bytes;
        for (const QVariant &b : m["bytes"].toList())
            bytes << b.toInt();
        const bool read = bytes[0] & 1;
        const QString address = "0x" + hex(bytes[0] >> 1);
        QString action = !m["answered"].toBool() ? tr("keine Antwort") : read ? tr("lesen") : tr("schreiben"), data, text;
        if (read && m["restart"].toBool() && previous.size() > 1 && previous[0] >> 1 == bytes[0] >> 1) {
            QString from;
            for (int i = 1; i < previous.size(); ++i)
                from += hex(previous[i]);
            action = tr("lesen ab 0x%1").arg(from);
            rows_.removeLast();
        }
        for (int i = 1; i < bytes.size(); ++i) {
            data += hex(bytes[i]) + " ";
            text += bytes[i] >= 32 && bytes[i] < 127 ? QChar(bytes[i]) : QChar('.');
        }
        rows_ << QVariantMap{{"time", m["time"]}, {"address", address}, {"action", action}, {"hex", data.trimmed()}, {"text", text}};
        previous = read ? QList<int>() : bytes;
    }
    const QString quality = tr("%1 Abtastungen/s, %2 % der Zeit erfasst").arg(qRound(r["rate"].toDouble())).arg(qRound(r["covered"].toDouble() * 100));
    if (!rows_.isEmpty())
        message_ = tr("%1 Zugriffe").arg(rows_.size()) + "  ·  " + quality;
    else if (r["edges"].toDouble() > 0)
        message_ = tr("Es gab Wechsel, aber kein lesbares I²C. Vielleicht ist der Bus zu schnell, oder es sind andere Leitungen.") + "  " + quality;
    else if (r["covered"].toDouble() < 0.7)
        message_ = tr("Nichts gefunden, aber es fehlen große Teile: Der Rechner oder der Adapter ist zu langsam.") + "  " + quality;
    else
        message_ = tr("Auf der Taktleitung kam kein Wechsel.") + "  " + quality;
    emit changed();
}

bool BusLog::save(const QUrl &file)
{
    QFile f(file.toLocalFile());
    QByteArray out;
    for (const QVariant &v : rows_) {
        const QVariantMap m = v.toMap();
        out += QString("%1 s\t%2\t%3\t%4\t%5\n").arg(m["time"].toDouble(), 0, 'f', 4).arg(m["address"].toString(), m["action"].toString(), m["hex"].toString(), m["text"].toString()).toUtf8();
    }
    const bool ok = f.open(QIODevice::WriteOnly) && f.write(out) == out.size() && f.flush();
    message_ = ok ? tr("Gespeichert: %1").arg(f.fileName()) : tr("Speichern nicht möglich: %1").arg(f.errorString());
    emit changed();
    return ok;
}
