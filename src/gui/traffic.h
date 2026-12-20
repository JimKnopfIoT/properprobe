// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "worker.h"

#include <QVariant>

// Turns the JTAG trace and the watched line into lists for QML.
namespace traffic {

struct Pin {
    int device, cell;
    QString name;
};

// Newest first; every entry has time, kind, text, bits, tdi, tdo, count and rate.
QVariantList commands(const properprobe::Trace &trace, const std::vector<properprobe::Device> &chips);
// The latest scans one by one, with the pins that changed. For a scan of the
// pins, tdo leaves out the test pattern behind them, mark tells whether it came
// back correctly ("ok", "bad", otherwise empty), and parts splits tdo into
// pieces that did ("changed") or did not change since the scan before.
QVariantList scans(const properprobe::Trace &trace, const std::vector<properprobe::Device> &chips,
                   const std::vector<Pin> &pins);
QVariantMap line(Worker &worker);
// Short name, empty if nothing is known.
QString name(const properprobe::Survey::Finding &f);

} // namespace traffic
