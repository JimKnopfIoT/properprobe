// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include <QObject>
#include <QTranslator>

// Language of the interface. The texts in the source are German, other
// languages come from src/i18n.
class Language : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString current READ current NOTIFY changed)
public:
    explicit Language(QObject *parent = nullptr) : QObject(parent) {}

    static bool known(const QString &code) { return code == "de" || code == "en"; }
    // The saved choice, otherwise German on German systems and English elsewhere.
    static QString preferred();
    QString current() const { return current_; }

    // Without saving it.
    void use(const QString &code);
    Q_INVOKABLE void choose(const QString &code);

signals:
    void changed();

private:
    QString current_;
    QTranslator app_, qt_;
};
