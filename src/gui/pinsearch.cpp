// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pinsearch.h"

#include "compat.h"
#include "match.h"

#include <algorithm>
#include <utility>

using namespace properprobe;

static const QString Simulated = "sim";

PinSearch::PinSearch(QObject *parent) : QObject(parent)
{
    open_ = [](const QString &path) -> std::unique_ptr<SerialLine> {
        if (path != Simulated)
            return openSerialPort(path.toStdString(), 115200);
        auto s = std::make_unique<SimJtagulator>();
        s->pause = 15;
        return s;
    };
    refresh();
}

PinSearch::~PinSearch()
{
    stop_ = true;
    if (thread_.joinable())
        thread_.join();
}

void PinSearch::refresh()
{
    ports_.clear();
    for (const auto &p : listSerialPorts(BlueTag::Vid, BlueTag::Pid)) // its serial number is a different one every time
        ports_ << QVariantMap{{"path", QString::fromStdString(p.path)}, {"name", "blueTag · " + QString::fromStdString(p.path.substr(5))}, {"kind", "bluetag"}};
    for (const auto &p : listSerialPorts(Jtagulator::Vid, Jtagulator::Pid))
        ports_ << QVariantMap{{"path", QString::fromStdString(p.path)},
                              {"name", QString::fromStdString(p.path.substr(5) + (p.serial.empty() ? "" : " · " + p.serial))}, {"kind", "jtagulator"}};
    ports_ << QVariantMap{{"path", Simulated}, {"name", tr("Simulation")}, {"kind", "jtagulator"}};
    emit changed();
}

void PinSearch::later(std::function<void()> f) { runIn(this, std::move(f)); }

void PinSearch::show(const QString &step, double progress)
{
    later([this, step, progress] {
        step_ = step;
        progress_ = progress;
        emit changed();
    });
}

QString PinSearch::problem(const std::string &s)
{
    if (s.find("cannot find a UART") != std::string::npos)
        return tr("Die originale Firmware blueTag 2.1.2 kann kein UART suchen. Dafür braucht der Pico die erweiterte Fassung.");
    if (s.find("still searching") != std::string::npos)
        return tr("Der Pico sucht noch weiter. Warten oder neu anstecken.");
    if (s.find("plug it in again") != std::string::npos)
        return tr("Der Pico arbeitet noch als Adapter. Vor einer neuen Suche einmal abziehen und wieder anstecken.");
    if (s.find("the blueTag does not answer") != std::string::npos)
        return tr("Der Pico antwortet nicht richtig. Neu anstecken und noch einmal versuchen.");
    if (s.find("not a JTAGulator") != std::string::npos)
        return tr("An diesem Anschluss antwortet kein JTAGulator.");
    if (s.find("as expected") != std::string::npos)
        return tr("Der JTAGulator antwortet nicht mehr richtig. Neu anstecken und noch einmal versuchen.");
    if (s.find("is gone") != std::string::npos || s.find("cannot write") != std::string::npos)
        return tr("Der JTAGulator wurde abgezogen.");
    if (s.find("cannot open") != std::string::npos)
        return tr("Der Anschluss lässt sich nicht öffnen: %1").arg(QString::fromStdString(s));
    return QString::fromStdString(s);
}

void PinSearch::run(const QString &path, double volts, std::function<void(Jtagulator &)> job)
{
    volts_ = volts;
    run(path, tr("Verbinde mit dem JTAGulator"), [this, path, volts, job = std::move(job)] {
        Jtagulator j(open_(path));
        later([this, v = QString::fromStdString(j.version())] { firmware_ = v; });
        if (!stop_) {
            j.setVoltage(volts);
            job(j);
        }
    });
}

void PinSearch::run(const QString &path, const QString &step, std::function<void()> job)
{
    if (thread_.joinable())
        thread_.join();
    busy_ = true;
    stop_ = false;
    path_ = path;
    progress_ = 0;
    message_.clear();
    step_ = step;
    emit changed();
    thread_ = std::thread([this, job = std::move(job)] {
        QString error;
        try {
            job();
        } catch (const std::exception &e) {
            error = problem(e.what());
        }
        later([this, error] {
            busy_ = false;
            message_ = error;
            if (!std::exchange(terminal_, false) && results_.isEmpty()) {
                done_ = error.isEmpty() && !stop_;
                if (stop_ && error.isEmpty())
                    message_ = isBlueTag(path_) && kind_ != "uart" ? tr("Abgebrochen. Der Pico sucht allein zu Ende, neu anstecken beendet das.") : tr("Suche abgebrochen");
            } else {
                done_ = !results_.isEmpty();
            }
            emit changed();
        });
    });
}

void PinSearch::start(const QString &path, double volts, int first, int last, const QString &kind)
{
    if (busy_ || path.isEmpty())
        return;
    done_ = false;
    kind_ = kind;
    results_.clear();
    firmware_.clear();
    const Progress step = [this](const QString &text) {
        return [this, text](double p) { show(text, p); return !stop_; };
    };
    if (isBlueTag(path))
        return run(path, tr("Verbinde mit dem Pico"), [this, path, first, last, kind, step] {
            BlueTag b([this, path] { return open_(path); });
            later([this, v = QString::fromStdString(b.version())] { firmware_ = v; });
            const QVariantList found = kind == "uart" ? searchUart(b, first, last, step) : searchBlueTag(b, last + 1, kind == "swd", step);
            later([this, found] { results_ = found; });
        });
    run(path, volts, [this, first, last, kind, step](Jtagulator &j) {
        const QVariantList found = kind == "swd"  ? searchSwd(j, first, last, step)
                                 : kind == "uart" ? searchUart(j, first, last, step)
                                                  : searchJtag(j, first, last, kind == "bypass", step);
        later([this, found] { results_ = found; });
    });
}

// Without escape sequences for colours and the cursor, which it does not show.
static QString plainText(const std::string &bytes, Utf8Decoder &decoder, int &escape)
{
    QString out;
    const QString text = decoder.decode(bytes);
    for (const QChar c : text) {
        if (escape == 1)
            escape = c == u'[' ? 2 : 0;
        else if (escape == 2)
            escape = c >= u'@' && c <= u'~' ? 0 : 2;
        else if (c == u'\x1b')
            escape = 1;
        else if (c == u'\n' || c == u'\t' || c.isPrint())
            out += c;
    }
    return out;
}

void PinSearch::openTerminal(int result)
{
    if (busy_ || result < 0 || result >= results_.size())
        return;
    const QVariantMap m = results_[result].toMap();
    const UartPins pins{m["txd"].toInt(), m["rxd"].toInt(), m["baud"].toInt()};
    toSend_.clear();
    const auto talk = [this, pins](UartFinder &j) {
        j.openTerminal(pins);
        later([this] {
            terminal_ = true;
            emit changed();
        });
        Utf8Decoder decoder;
        int escape = 0;
        while (!stop_) {
            std::string out;
            {
                const std::lock_guard lock(sending_);
                out.swap(toSend_);
            }
            j.send(out);
            const QString text = plainText(j.receive(50), decoder, escape);
            if (!text.isEmpty())
                later([this, text] { emit received(text); });
        }
        j.closeTerminal();
    };
    if (isBlueTag(path_))
        return run(path_, tr("Verbinde mit dem Pico"), [this, path = path_, talk] {
            BlueTag b([this, path] { return open_(path); });
            talk(b);
        });
    run(path_, volts_, talk);
}

void PinSearch::send(const QString &text)
{
    const std::lock_guard lock(sending_);
    toSend_ += text.toStdString();
}

QString PinSearch::address(int result) const
{
    if (result < 0 || result >= results_.size() || path_ == Simulated)
        return {};
    const QVariantMap m = results_[result].toMap();
    if (isBlueTag(path_))
        return QString::fromStdString(blueTagAddress({m["tdi"].toInt(), m["tdo"].toInt(), m["tck"].toInt(), m["tms"].toInt()}));
    for (const auto &p : listSerialPorts(Jtagulator::Vid, Jtagulator::Pid))
        if (p.path == path_.toStdString())
            return QString::fromStdString(jtagulatorAddress(p.serial, volts_, {m["tdi"].toInt(), m["tdo"].toInt(), m["tck"].toInt(), m["tms"].toInt()}));
    return {};
}

static QVariantList idList(const PinReport &r)
{
    QVariantList ids;
    for (const auto &v : r.ids)
        ids << QVariantMap{{"id", "0x" + QString::number(v.id, 16).rightJustified(8, '0').toUpper()},
                           {"text", isArmDebugPort(v.id) ? PinSearch::tr("ARM-Debug-Anschluss") : QString(manufacturer(v.id))},
                           {"votes", v.votes}};
    return ids;
}

static constexpr int Reads = 10;

QVariantList PinSearch::searchJtag(Jtagulator &j, int first, int last, bool bypass, const Progress &step)
{
    QVariantList results;
    const auto found = bypass ? j.searchBypass(first, last, step(tr("Suche alle vier Leitungen")))
                              : j.search(first, last, step(tr("Suche TDO, TCK und TMS")));
    for (JtagPins p : found) {
        if (stop_)
            break;
        if (!bypass)
            p.tdi = j.findTdi(p, first, last, step(tr("Suche TDI")));
        show(tr("Messe die Verbindung nach"), 1);
        const PinReport r = j.judge(p, Reads);
        int passed = 0, chips = 0;
        for (int i = 0; i < Reads && r.ids.empty(); ++i) // nothing else to compare
            if (const int n = j.testBypass(p); n > 0)
                ++passed, chips = n;
        results << QVariantMap{{"tdi", p.tdi}, {"tdo", p.tdo}, {"tck", p.tck}, {"tms", p.tms},
                               {"ids", idList(r)}, {"reads", Reads}, {"passed", passed}, {"chips", chips},
                               {"reliable", r.reliable() || passed == Reads}};
    }
    return results;
}

QVariantList PinSearch::searchBlueTag(BlueTag &b, int channels, bool swd, const Progress &step)
{
    const auto search = [&](const QString &text) { return swd ? b.searchSwd(channels, step(text)) : b.searchJtag(channels, step(text)); };
    const auto start = std::chrono::steady_clock::now();
    const auto found = search(swd ? tr("Suche SWCLK und SWDIO") : tr("Suche alle vier Leitungen"));
    if (found.empty() || stop_)
        return {};
    // It reads the ids once only, so a short search is repeated.
    const BlueTag::Found f = found[0];
    const bool quick = std::chrono::steady_clock::now() - start < std::chrono::seconds(3);
    PinReport r{f.jtag, {}, 1};
    for (uint32_t id : f.ids)
        r.ids.push_back({id, 1});
    for (; quick && r.reads < 3 && !stop_; ++r.reads) {
        const auto again = search(tr("Messe die Verbindung nach"));
        for (size_t i = 0; !again.empty() && i < std::min(r.ids.size(), again[0].ids.size()); ++i)
            r.ids[i].votes += again[0].ids[i] == r.ids[i].id;
    }
    QVariantMap m{{"ids", idList(r)}, {"reads", r.reads}, {"reliable", r.reliable()}};
    if (swd) {
        m["swclk"] = f.swd.swclk;
        m["swdio"] = f.swd.swdio;
    } else {
        m["tdi"] = f.jtag.tdi;
        m["tdo"] = f.jtag.tdo;
        m["tck"] = f.jtag.tck;
        m["tms"] = f.jtag.tms;
    }
    return {m};
}

QVariantList PinSearch::searchSwd(Jtagulator &j, int first, int last, const Progress &step)
{
    QVariantList results;
    for (const SwdPins &p : j.searchSwd(first, last, step(tr("Suche SWCLK und SWDIO")))) {
        if (stop_)
            break;
        show(tr("Messe die Verbindung nach"), 1);
        const PinReport r = j.judge(p, Reads);
        results << QVariantMap{{"swclk", p.swclk}, {"swdio", p.swdio}, {"ids", idList(r)}, {"reads", Reads}, {"reliable", r.reliable()}};
    }
    return results;
}

QVariantList PinSearch::searchUart(UartFinder &j, int first, int last, const Progress &step)
{
    QVariantList results;
    for (UartPins p : j.listenUart(first, last, 30, step(tr("Lausche. Meldet sich das Board nur beim Start, jetzt aus- und einschalten")))) {
        if (stop_)
            break;
        std::string sample;
        if (p.baud <= j.maxBaud())
            p.rxd = j.findRxd(p, first, last, &sample, step(tr("Suche RXD")));
        const auto readable = std::count_if(sample.begin(), sample.end(), [](char c) { return c == '\r' || c == '\n' || (c >= ' ' && c < 127); });
        Utf8Decoder decoder;
        int escape = 0;
        results << QVariantMap{{"txd", p.txd}, {"rxd", p.rxd}, {"baud", p.baud},
                               {"sample", plainText(sample, decoder, escape).trimmed().left(300)},
                               {"terminal", p.baud <= j.maxBaud()},
                               {"reliable", sample.empty() || readable > 0.8 * double(sample.size())}};
    }
    return results;
}

QString PinSearch::bypassTime(int first, int last) const
{
    const double minutes = Jtagulator::bypassSeconds(first, last) / 60;
    return minutes < 1 ? tr("unter 1 Minute") : minutes < 90 ? tr("etwa %1 min").arg(qRound(minutes)) : tr("etwa %1 h").arg(minutes / 60, 0, 'f', 1);
}
