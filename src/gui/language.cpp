// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "language.h"

#include <QCoreApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QSettings>

QString Language::preferred()
{
    const QString saved = QSettings().value("language").toString();
    if (known(saved))
        return saved;
    return QLocale::system().uiLanguages().value(0).startsWith("de") ? "de" : "en";
}

void Language::use(const QString &code)
{
    if (!known(code) || code == current_)
        return;
    QCoreApplication::removeTranslator(&app_);
    QCoreApplication::removeTranslator(&qt_);
    // Qt's own texts, e.g. in file dialogs. They are English in the source.
    if (code != "en" && qt_.load("qtbase_" + code, QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        QCoreApplication::installTranslator(&qt_);
    if (code != "de" && app_.load(":/i18n/properprobe_" + code))
        QCoreApplication::installTranslator(&app_);
    current_ = code;
    emit changed();
}

void Language::choose(const QString &code)
{
    if (!known(code))
        return;
    QSettings().setValue("language", code);
    use(code);
}
