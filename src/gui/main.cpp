// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "items.h"
#include "language.h"
#include "packageview.h"

#include <QCommandLineParser>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    app.setOrganizationName("properprobe");
    app.setApplicationName("properprobe");
    app.setApplicationVersion(APP_VERSION);
    QQuickStyle::setStyle("Basic");
    QFont font;
    font.setFamilies({"Fira Sans", "Noto Sans"});
    app.setFont(font);

    // The help text needs the language before the options are parsed.
    Language language;
    QString code = Language::preferred();
    const QStringList raw = app.arguments();
    for (int i = 1; i < raw.size(); ++i) {
        if (raw[i] == "--language")
            code = raw.value(i + 1);
        else if (raw[i].startsWith("--language="))
            code = raw[i].section('=', 1);
    }
    language.use(Language::known(code) ? code : Language::preferred());

    QCommandLineParser args;
    args.addHelpOption();
    args.addVersionOption();
    args.addPositionalArgument("project", QCoreApplication::translate("main", "Projektdatei"), "[project.pprobe]");
    const QCommandLineOption demo("demo", QCoreApplication::translate("main", "Startet mit dem simulierten Demo-Board."));
    const QCommandLineOption shot("screenshot", QCoreApplication::translate("main", "Speichert nach --delay Sekunden ein Bild und endet."), "file");
    const QCommandLineOption delay("delay", QCoreApplication::translate("main", "Wartezeit für --screenshot."), "seconds", "3");
    const QCommandLineOption arm("arm", QCoreApplication::translate("main", "Wartet nach dem Verbinden sofort auf den Trigger."));
    const QCommandLineOption chip("chip", QCoreApplication::translate("main", "Zeigt das Gehäuse dieses Chips, der erste ist 0."), "number");
    const QCommandLineOption lang("language", QCoreApplication::translate("main", "Sprache der Oberfläche, nur für diesen Start: de oder en."), "code");
    const QCommandLineOption open("open", QCoreApplication::translate("main", "Öffnet ein Fenster: jtag, query, i2c, danger, pins, firmware, device, extest, chips oder den Namen eines Pins."), "window");
    args.addOptions({demo, arm, chip, open, shot, delay, lang});
    args.process(app);
    if (args.isSet(lang) && !Language::known(args.value(lang))) {
        qCritical().noquote() << QCoreApplication::translate("main", "Unbekannte Sprache, möglich sind de und en.");
        return 2;
    }

    qmlRegisterType<WaveView>("ProperProbe.Items", 1, 0, "WaveView");
    qmlRegisterType<PackageView>("ProperProbe.Items", 1, 0, "PackageView");
    qmlRegisterType<SpaceBackground>("ProperProbe.Items", 1, 0, "SpaceBackground");
    Session session;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("session", &session);
    engine.rootContext()->setContextProperty("language", &language);
    QObject::connect(&language, &Language::changed, &engine, [&] {
        session.languageChanged();
        engine.retranslate();
    });
    engine.loadFromModule("ProperProbe", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;

    if (args.isSet(chip))
        engine.rootObjects().first()->setProperty("chip", args.value(chip).toInt());
    session.refreshAdapters();
    if (args.isSet(arm))
        QObject::connect(&session, &Session::triggerChanged, &app, [&session, done = false]() mutable {
            // The conditions arrive one by one; wait until all of them are there.
            if (!done && session.triggerUsable()) {
                done = true;
                QMetaObject::invokeMethod(&session, &Session::armTrigger, Qt::QueuedConnection);
            }
        });
    if (args.isSet(demo))
        session.openDemo();
    else if (!args.positionalArguments().isEmpty())
        session.loadProject(QUrl::fromLocalFile(args.positionalArguments().first()));
    QObject *root = engine.rootObjects().first();
    const QString extra = args.value(open);
    // Windows of their own, and dialogs inside the main window.
    const QStringList windows{"jtag", "query", "i2c", "danger", "firmware", "pins", "pins-swd", "pins-bypass", "pins-uart", "pins-terminal", "pins-pico", "pins-pico-wires", "pins-pico-uart"}, dialogs{"device", "extest", "chips"};
    QTimer wait; // until the chain and its pins are known
    QObject::connect(&wait, &QTimer::timeout, &app, [&, root] {
        const int pin = session.findPin(extra);
        if (windows.contains(extra) || dialogs.contains(extra) ? (extra.startsWith("pins") || extra == "firmware" || session.state() != "idle") && !session.busy() : pin >= 0) {
            wait.stop();
            if (dialogs.contains(extra))
                QMetaObject::invokeMethod(root, "openDialog", QVariant(extra));
            else if (extra == "jtag")
                QMetaObject::invokeMethod(root, "openJtag");
            else if (extra == "i2c")
                QMetaObject::invokeMethod(root, "openBus");
            else if (extra == "danger")
                QMetaObject::invokeMethod(root, "openDanger");
            else if (extra.startsWith("pins"))
                QMetaObject::invokeMethod(root, "openPins", Q_ARG(QVariant, extra.mid(5)));
            else if (extra == "firmware")
                QMetaObject::invokeMethod(root, "openFirmware");
            else if (extra == "query")
                QMetaObject::invokeMethod(root, "openQuery");
            else
                QMetaObject::invokeMethod(root, "openLine", QVariant(pin));
        }
    });
    if (!extra.isEmpty())
        wait.start(100);
    if (args.isSet(shot)) {
        auto *window = qobject_cast<QQuickWindow *>(root);
        if (!extra.isEmpty() && !dialogs.contains(extra) && !extra.startsWith("pins") && extra != "firmware")
            window = root->findChild<QQuickWindow *>(windows.contains(extra) ? extra : QString("line"));
        QTimer::singleShot(int(args.value(delay).toDouble() * 1000), &app, [&app, window, file = args.value(shot)] {
            app.exit(window && window->grabWindow().save(file) ? 0 : 1);
        });
    }
    return app.exec();
}
