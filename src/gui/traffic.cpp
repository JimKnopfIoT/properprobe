// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "traffic.h"

#include <QCoreApplication>
#include <QStringList>

using namespace properprobe;

namespace traffic {

QVariantList commands(const Trace &trace, const std::vector<Device> &chips)
{
    const auto names = [&](const std::vector<std::string> &n) {
        QStringList l;
        for (size_t i = 0; i < n.size(); ++i)
            l << QCoreApplication::translate("Traffic", "Chip %1").arg(i) + " " + QString::fromStdString(n[i]);
        return l.join("  ·  ");
    };
    QVariantList out;
    std::vector<std::string> active; // instructions, empty: unknown
    bool reset = false;              // the chips offer their IDCODE
    for (const TraceEntry &e : trace.entries()) {
        QString text;
        switch (e.kind) {
        case TraceEntry::Reset:
            active.clear();
            reset = true;
            text = QCoreApplication::translate("Traffic", "Alle Chips zurückgesetzt");
            break;
        case TraceEntry::Ir:
            active = instructionNames(e.tdi, chips);
            reset = false;
            text = active.empty() ? QCoreApplication::translate("Traffic", "Länge der Befehlsregister messen") : names(active);
            break;
        case TraceEntry::Dr:
            text = reset ? QCoreApplication::translate("Traffic", "IDCODE lesen") : active.empty() ? QCoreApplication::translate("Traffic", "Daten") : names(active);
            break;
        }
        const double length = e.last - e.time;
        out.prepend(QVariantMap{{"time", e.time}, {"kind", e.kind == TraceEntry::Reset ? "RESET" : e.kind == TraceEntry::Ir ? "IR" : "DR"},
                                {"text", text}, {"bits", int(e.tdi.size())},
                                {"tdi", QString::fromStdString(toHex(e.tdi))}, {"tdo", QString::fromStdString(toHex(e.tdo))},
                                {"count", double(e.count)}, {"rate", e.count > 1 && length > 0 ? double(e.count - 1) / length : 0.0}});
    }
    return out;
}

static QVariantList compare(const QString &now, const QString &before)
{
    QVariantList parts;
    for (int i = 0; i < now.size();) {
        const bool changed = before.size() == now.size() && now[i] != before[i];
        int end = i + 1;
        while (end < now.size() && (before.size() == now.size() && now[end] != before[end]) == changed)
            ++end;
        parts << QVariantMap{{"text", now.mid(i, end - i)}, {"changed", changed}};
        i = end;
    }
    return parts;
}

QVariantList scans(const Trace &trace, const std::vector<Device> &chips, const std::vector<Pin> &pins)
{
    QVariantList out;
    Bits before;
    for (const TraceEntry &e : trace.recent()) {
        QStringList changed;
        size_t length = 32; // the mark behind the data
        for (const Device &d : chips)
            length += d.bsdl && d.mode != Mode::Bypass ? size_t(d.bsdl->boundaryLength) : 1;
        const bool scan = e.kind == TraceEntry::Dr && e.tdo.size() == length;
        if (scan && before.size() == length) {
            size_t start = 0;
            for (size_t d = 0; d < chips.size(); ++d) {
                for (const Pin &p : pins) {
                    if (p.device != int(d) || p.cell < 0 || chips[d].mode == Mode::Bypass)
                        continue;
                    const size_t bit = start + size_t(p.cell);
                    if (bit < length && e.tdo[bit] != before[bit])
                        changed << p.name + (e.tdo[bit] ? " ↑" : " ↓");
                }
                start += chips[d].bsdl && chips[d].mode != Mode::Bypass ? size_t(chips[d].bsdl->boundaryLength) : 1;
            }
        }
        const bool known = scan && before.size() == length;
        const auto hex = [&](const Bits &b) { // without the mark
            return QString::fromStdString(toHex(scan ? Bits(b.begin(), b.end() - 32) : b));
        };
        const QString tdo = hex(e.tdo);
        const QVariantList parts = compare(tdo, known ? hex(before) : QString());
        uint32_t mark = 0;
        for (size_t i = 0; scan && i < 32; ++i)
            mark |= uint32_t(e.tdo[length - 32 + i] ? 1 : 0) << i;
        before = scan ? e.tdo : Bits();
        out.prepend(QVariantMap{{"time", e.time}, {"kind", e.kind == TraceEntry::Reset ? "RESET" : e.kind == TraceEntry::Ir ? "IR" : "DR"},
                                {"text", !changed.isEmpty() ? changed.join("  ·  ") : known ? QCoreApplication::translate("Traffic", "keine Änderung") : QString()},
                                {"changed", !changed.isEmpty()}, {"bits", int(e.tdi.size())},
                                {"tdi", QString::fromStdString(toHex(e.tdi))}, {"tdo", tdo}, {"parts", parts},
                                {"mark", !scan ? "" : mark == Sentinel ? "ok" : "bad"},
                                {"count", 1.0}, {"rate", 0.0}});
    }
    return out;
}

QString name(const Survey::Finding &f)
{
    switch (f.kind) {
    case Survey::Finding::None: return {};
    case Survey::Finding::Fast: return QCoreApplication::translate("Traffic", "schnelles Signal");
    case Survey::Finding::Clock:
        return QCoreApplication::translate("Traffic", "Takt %1")
            .arg(f.frequency < 1000 ? QString::number(f.frequency, 'f', 0) + " Hz" : QString::number(f.frequency / 1000, 'f', 2) + " kHz");
    case Survey::Finding::Uart: return QCoreApplication::translate("Traffic", "UART %1 Baud").arg(f.baud);
    case Survey::Finding::I2cClock: return QCoreApplication::translate("Traffic", "I²C Takt (SCL)");
    case Survey::Finding::I2cData: return QCoreApplication::translate("Traffic", "I²C Daten (SDA)");
    }
    return {};
}

QVariantMap line(Worker &worker)
{
    const LineReport r = worker.lineReport();
    const char *kinds[] = {"unknown", "quiet", "fast", "clock", "uart"};
    QString text, hex;
    const size_t from = r.bytes.size() > 400 ? r.bytes.size() - 400 : 0;
    for (size_t i = from; i < r.bytes.size(); ++i) {
        const uint8_t b = r.bytes[i];
        text += b >= 32 && b < 127 ? QChar(b) : QChar(0xb7);
        hex += QString("%1 ").arg(b, 2, 16, QChar('0')).toUpper();
    }
    QVariantList wave; // lengths of equal levels in samples, the first one is low
    const Bits w = worker.lineWindow();
    int run = 0;
    uint8_t level = 0;
    for (uint8_t b : w) {
        if (b != level) {
            wave << run;
            run = 0;
            level = b;
        }
        ++run;
    }
    wave << run;
    return {{"kind", kinds[r.kind]}, {"level", r.level}, {"seconds", r.seconds}, {"rate", r.step > 0 ? 1 / r.step : 0.0},
            {"edges", double(r.edges)}, {"shortest", r.shortest}, {"median", r.median}, {"frequency", r.frequency},
            {"duty", r.duty}, {"baud", r.baud}, {"text", text}, {"hex", hex}, {"wave", wave}, {"samples", int(w.size())}};
}

} // namespace traffic
