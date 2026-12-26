// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <QObject>

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#include <QTextCodec>
#else
#include <QStringDecoder>
#endif

// The app for Sailfish OS uses these files too, with Qt 5.6.

#if QT_VERSION < QT_VERSION_CHECK(5, 10, 0)
using qsizetype = int;
#endif

// Runs f later in the thread of `context`, unless that is gone by then.
template <typename F> void runIn(QObject *context, F f)
{
#if QT_VERSION < QT_VERSION_CHECK(5, 10, 0)
    QObject source;
    QObject::connect(&source, &QObject::destroyed, context, std::move(f), Qt::QueuedConnection);
#else
    QMetaObject::invokeMethod(context, std::move(f), Qt::QueuedConnection);
#endif
}

// UTF-8 that arrives in pieces.
class Utf8Decoder {
public:
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QString decode(const std::string &s) { return decoder_.toUnicode(s.data(), int(s.size())); }

private:
    QTextDecoder decoder_{QTextCodec::codecForName("UTF-8")};
#else
    QString decode(const std::string &s) { return decoder_.decode(QByteArrayView(s.data(), qsizetype(s.size()))); }

private:
    QStringDecoder decoder_{QStringDecoder::Utf8};
#endif
};
