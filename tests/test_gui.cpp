// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sim_bluetag.h"
#include "fake_stm32.h"
#include "items.h"
#include "packageview.h"
#include "simchain.h"

#include <cmath>

#include <QPainter>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

// An EEPROM is read every 6 ms, 10 kHz, as soon as the board has power.
using namespace properprobe;

class I2cBoard : public Transport {
public:
    explicit I2cBoard(std::atomic<bool> &power) : power_(power)
    {
        alpha_ = std::make_shared<Bsdl>(loadBsdl(TEST_DATA "/alpha.bsd"));
        sim_.add(alpha_);
        put("1111", "1100");
        byte(0xa0, 0);
        byte(0x29, 0);
        put("0110", "1100"); // start again without a stop
        byte(0xa1, 0);
        byte(0x4b, 0);
        byte(0x17, 1);
        put("0111", "0001");
    }
    void clock(const Bits &tms, const Bits &tdi, Bits *tdo) override
    {
        if (power_ != powered_)
            sim_.setPower(powered_ = power_);
        if (tdo)
            tdo->clear();
        for (size_t i = 0; i < tms.size(); ++i) {
            const size_t q = size_t(std::fmod(time_ += 1 / hz_, 0.006) * 40000);
            sim_.device(0).boundary[2] = q < scl_.size() ? scl_[q] : 1;
            sim_.device(0).boundary[3] = q < sda_.size() ? sda_[q] : 1;
            Bits one;
            sim_.clock({tms[i]}, {tdi[i]}, &one);
            if (tdo)
                tdo->push_back(one[0]);
        }
    }
    double setSpeed(double hz) override { return hz_ = hz; }
    double burstSpeed() const override { return 1e6; }
    std::shared_ptr<const Bsdl> alpha_;
    std::atomic<double> hz_ = 4e6;

private:
    void put(const char *c, const char *d)
    {
        for (; *c; ++c, ++d) {
            scl_.push_back(*c == '1');
            sda_.push_back(*d == '1');
        }
    }
    void byte(int v, int ack)
    {
        for (int i = 8; i >= 0; --i)
            put("0110", ((v << 1 | ack) >> i) & 1 ? "1111" : "0000");
    }
    std::atomic<bool> &power_;
    bool powered_ = true;
    SimChain sim_;
    Bits scl_, sda_;
    double time_ = 0;
};

class GuiTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("properprobe-test");
        QCoreApplication::setApplicationName("properprobe-test");
        QSettings().clear();
    }

    void filter()
    {
        QVERIFY(PinFilter::matches("P3V3_OK", ""));
        QVERIFY(PinFilter::matches("P3V3_OK", "v3"));
        QVERIFY(PinFilter::matches("P3V3_OK", "*_EN OR *_ok"));
        QVERIFY(PinFilter::matches("D(1)", "*(1)"));
        QVERIFY(!PinFilter::matches("P3V3_OK", "*_EN|RESET"));
        QVERIFY(!PinFilter::matches("P3V3_OK", "P3V3*_O"));
    }

    void recordsDemo()
    {
        Session s;
        WaveView view;
        view.setSize({800, 600});
        view.setSession(&s);
        s.openDemo();
        QTRY_COMPARE(s.state(), "running");
        QCOMPARE(s.devices().size(), 2);
        QVERIFY(s.waves()->count() > 10);
        QCOMPARE(s.watch()->count(), 4);
        QTRY_VERIFY_WITH_TIMEOUT(s.endTime() > 1.4, 5000);
        QVERIFY(s.rate() > 20);

        int en = -1;
        s.pins()->setText("P3V3_EN");
        QCOMPARE(s.pins()->count(), 1);
        en = s.pins()->pinIndexes().first();
        s.pins()->setText("");
        const int count = s.waves()->count();
        s.toggleWave(en);
        QCOMPARE(s.waves()->count(), count - 1);
        s.toggleWave(en);
        QCOMPARE(s.waves()->count(), count);
        s.waves()->move(count - 1, 0);
        QCOMPARE(s.waves()->rows[0].pin, en);
        s.rename(en, "HAUPTSPANNUNG");

        s.stop();
        QCOMPARE(s.state(), "ready");
        const int track = s.waves()->track(0);
        QCOMPARE(s.capture().at(track, 0.7), properprobe::Level::Low);
        QCOMPARE(s.capture().at(track, 1.2), properprobe::Level::High);

        // A click near the edge finds the edge itself.
        view.fit();
        const double edge = s.capture().tracks()[size_t(track)].changes[1].time;
        view.placeCursor((edge - view.start()) / view.span() * 800 + 4, WaveView::AxisHeight + 5, false);
        QCOMPARE(view.cursorA(), edge);
        QCOMPARE(s.valueTime(), edge);
        QImage image(800, 600, QImage::Format_RGB32);
        QPainter p(&image);
        view.paint(&p);

        // Each cursor can be removed on its own.
        const double a = (edge - view.start()) / view.span() * 800, b = a > 400 ? a - 200 : a + 200, below = WaveView::AxisHeight + 50;
        view.placeCursor(b, 0, true);
        QCOMPARE(view.cursorAt(a + 3, below, false), "A");
        QCOMPARE(view.cursorAt(b - 3, below, false), "B");
        QCOMPARE(view.cursorAt(b - 3, below, true), "");
        QCOMPARE(view.cursorAt((a + b) / 2, below, false), "");
        double cross = b; // right of the text
        while (cross < 800 && view.cursorAt(cross, 14, true).isEmpty())
            ++cross;
        QCOMPARE(view.cursorAt(cross, 14, true), "B");
        view.clearCursor(true);
        QCOMPARE(view.cursorB(), -1.0);
        QCOMPARE(view.cursorAt(cross, 14, true), "");
        QCOMPARE(view.cursorA(), edge);
        view.placeCursor(b, 0, true);
        view.clearCursor(false);
        QVERIFY(view.cursorA() < 0 && view.cursorB() >= 0 && s.valueTime() < 0);
        view.clearCursors();
        view.placeCursor(a + 4, WaveView::AxisHeight + 5, false);
        QCOMPARE(view.cursorA(), edge);

        QTemporaryDir dir;
        s.exportVcd(QUrl::fromLocalFile(dir.filePath("a.vcd")));
        QVERIFY(QFileInfo(dir.filePath("a.vcd")).size() > 500);
        const QUrl project = QUrl::fromLocalFile(dir.filePath("a.pprobe"));
        s.saveProject(project);
        QCOMPARE(s.projectName(), "a");

        Session t;
        t.loadProject(project);
        QTRY_COMPARE(t.projectName(), "a");
        QCOMPARE(t.state(), "ready");
        QCOMPARE(t.waves()->count(), count);
        QCOMPARE(t.waves()->data(t.waves()->index(0), WaveModel::LabelRole).toString(), "HAUPTSPANNUNG");
        QCOMPARE(t.watch()->count(), 4);

        s.clear();
        QVERIFY(s.capture().empty());
        QCOMPARE(view.cursorA(), -1.0);
        s.start();
        QTRY_VERIFY(s.endTime() > 0.1);
        QVERIFY(s.endTime() < 2);
        s.closeAdapter();
        QCOMPARE(s.state(), "idle");
        QCOMPARE(s.waves()->count(), 0);
    }

    void trigger()
    {
        Session s;
        WaveView view;
        view.setSize({800, 600});
        view.setSession(&s);
        s.openDemo();
        QTRY_COMPARE(s.state(), "running");
        QVERIFY(s.triggerUsable()); // the demo brings a condition
        s.clearWaves();
        QVERIFY(!s.triggerUsable());
        s.armTrigger();
        QCOMPARE(s.triggerState(), "off");

        s.pins()->setText("P2V5_OK");
        s.addWaves(s.pins()->pinIndexes());
        s.waves()->setTrigger(0, int(properprobe::TriggerKind::Rising));
        s.setTriggerBefore(0.3);
        s.setTriggerAfter(0.2);
        s.armTrigger();
        QCOMPARE(s.triggerState(), "armed");
        QTRY_VERIFY(s.endTime() > 0.7);
        QVERIFY(s.beginTime() > 0.2); // only the history is kept
        QTRY_COMPARE_WITH_TIMEOUT(s.triggerState(), "done", 4000);
        QCOMPARE(s.state(), "ready");
        const double t = s.triggerTime();
        QVERIFY(t > 1.44 && t < 1.6); // P2V5_OK rises at 1.45 s
        QVERIFY(qAbs(s.beginTime() - (t - 0.3)) < 1e-9);
        QVERIFY(s.endTime() >= t + 0.2 && s.endTime() < t + 0.6);
        const int track = s.waves()->track(0);
        QCOMPARE(s.capture().at(track, t - 1e-6), properprobe::Level::Low);
        QCOMPARE(s.capture().at(track, t), properprobe::Level::High);
        const int inValue = s.pins()->roleNames().key("inValue");
        QCOMPARE(s.pins()->index(0, 0).data(inValue).toString(), "1"); // still shown when stopped
        QVERIFY(!view.follow());
        QVERIFY(view.start() < s.beginTime() && view.start() + view.span() > s.endTime());

        QTemporaryDir dir;
        const QUrl project = QUrl::fromLocalFile(dir.filePath("t.pprobe"));
        s.saveProject(project);
        Session u;
        u.loadProject(project);
        QTRY_COMPARE(u.projectName(), "t");
        QVERIFY(u.triggerUsable());
        QCOMPARE(u.triggerBefore(), 0.3);

        const double paused = s.endTime();
        s.start(); // unchanged pins must be recorded again after a pause
        QTRY_VERIFY(s.endTime() > paused + 0.2);
        QVERIFY(s.capture().at(track, s.endTime()) != properprobe::Level::Gap);
        s.stop();

        s.armTrigger();
        QCOMPARE(s.triggerTime(), -1.0);
        s.stop();
        QCOMPARE(s.triggerState(), "off");
        s.waves()->removeRow(0);
        QVERIFY(!s.triggerUsable());
    }

    void bus()
    {
        Session s;
        WaveView view;
        view.setSize({800, 600});
        view.setSession(&s);
        s.openDemo();
        QTRY_COMPARE(s.state(), "running");
        s.clearWaves();
        s.pins()->setText("P*_EN");
        const QVariantMap m = s.suggestBus(s.pins()->pinIndexes());
        QCOMPARE(m["output"].toBool(), true); // enables have no input cell
        QList<int> pins;
        for (const QVariant &v : m["pins"].toList())
            pins << v.toInt();
        QCOMPARE(pins.size(), 5);
        QVERIFY(!s.addBus("x", {pins[0]}, true));
        QVERIFY(!s.addBus("x", {pins[0], 9999}, true));
        QVERIFY(s.addBus("EN", pins, true));
        s.toggleWave(pins[0]); // the pin itself is still free
        QCOMPARE(s.waves()->count(), 2);
        s.waves()->setTrigger(0, int(properprobe::TriggerKind::High));
        QVERIFY(!s.triggerUsable());
        const auto value = [](Session &x) { return x.waves()->data(x.waves()->index(0), WaveModel::ValueRole).toString(); };
        QTRY_COMPARE_WITH_TIMEOUT(value(s), "18", 5000); // P3V3 and P2V5 of five
        s.stop();
        QCOMPARE(value(s), "18");
        view.fit();
        const double edge = s.capture().tracks()[size_t(s.waves()->tracks(0)[1])].changes[1].time;
        view.placeCursor((edge - view.start()) / view.span() * 800 - 3, WaveView::AxisHeight + 5, false);
        QCOMPARE(view.cursorA(), edge);
        QCOMPARE(value(s), "18");
        s.setValueTime(edge - 0.01);
        QCOMPARE(value(s), "10");
        QImage image(800, 600, QImage::Format_RGB32);
        QPainter p(&image);
        view.paint(&p);
        view.zoom(1e4, 400); // everything within a few pixels
        view.paint(&p);
        view.zoom(1e-9, 400);
        view.paint(&p);

        QTemporaryDir dir;
        const QUrl project = QUrl::fromLocalFile(dir.filePath("b.pprobe"));
        s.saveProject(project);
        Session t;
        t.loadProject(project);
        QTRY_COMPARE(t.projectName(), "b");
        QCOMPARE(t.waves()->count(), 2);
        QVERIFY(t.waves()->rows == s.waves()->rows);

        // Another chip definition without these pins removes the bus.
        s.assignBsdl(0, QUrl::fromLocalFile(TEST_DATA "/alpha.bsd"));
        QCOMPARE(s.waves()->count(), 0);
        s.waves()->removeRow(0);
    }

    void busTrigger()
    {
        Session s;
        s.openDemo();
        QTRY_COMPARE(s.state(), "running");
        s.clearWaves();
        s.pins()->setText("P*_EN");
        QVERIFY(s.addBus("EN", s.pins()->pinIndexes(), true)); // P3V3 is the highest bit
        QVERIFY(!s.triggerUsable());
        QVERIFY(!s.waves()->setMatch(0, "20")); // five bits only
        QVERIFY(!s.waves()->setMatch(1, "1"));
        QVERIFY(s.waves()->setMatch(0, "1c"));
        QVERIFY(s.triggerUsable());
        s.setTriggerBefore(0.5);
        s.setTriggerAfter(0.1);
        s.armTrigger();
        QTRY_COMPARE_WITH_TIMEOUT(s.triggerState(), "done", 5000);
        const double t = s.triggerTime();
        QVERIFY(t > 1.49 && t < 1.65); // P1V8_EN rises at 1.5 s
        s.setValueTime(t);
        QCOMPARE(s.waves()->data(s.waves()->index(0), WaveModel::ValueRole).toString(), "1C");

        QTemporaryDir dir;
        const QUrl project = QUrl::fromLocalFile(dir.filePath("m.pprobe"));
        s.saveProject(project);
        Session u;
        u.loadProject(project);
        QTRY_COMPARE(u.projectName(), "m");
        QCOMPARE(u.waves()->rows[0].match, "1C");
        QVERIFY(u.triggerUsable());
        u.assignBsdl(0, QUrl::fromLocalFile(TEST_DATA "/alpha.bsd"));
        QVERIFY(!u.triggerUsable());

        QVERIFY(s.waves()->setMatch(0, ""));
        QVERIFY(!s.triggerUsable());
        s.waves()->setMatch(0, "X1");
        s.waves()->removeRow(0);
        QVERIFY(!s.triggerUsable());
    }

    void importsNames()
    {
        Session s;
        s.openDemo();
        QTRY_COMPARE(s.state(), "running");
        QTRY_VERIFY(s.endTime() > 0.1);
        QTemporaryDir dir;
        const auto write = [&](const char *name, const QByteArray &text) {
            QFile f(dir.filePath(name));
            if (f.open(QIODevice::WriteOnly))
                f.write(text);
            return QUrl::fromLocalFile(f.fileName());
        };
        const int first = s.waves()->rows[0].pin; // P3V3_EN, pin 2 of chip 0
        s.importNames(0, write("a.qsf", "set_location_assignment PIN_2 -to main_en\n"
                                        "set_location_assignment PIN_99 -to nowhere\n"));
        QVERIFY2(s.status().startsWith("1 von 2"), qPrintable(s.status()));
        QCOMPARE(s.labels({first}), QStringList("main_en"));
        QCOMPARE(s.waves()->data(s.waves()->index(0), WaveModel::LabelRole).toString(), "main_en");
        s.pins()->setText("BOOT_DONE"); // pin 2 of the other chip
        QCOMPARE(s.pins()->count(), 1);
        s.importNames(1, write("b.ucf", "NET \"done<0>\" LOC = \"P2\";\n"));
        QCOMPARE(s.status(), "1 Namen übernommen");
        s.importNames(0, write("c.ucf", "NET \"x\" LOC = \"A7\";\n"));
        QVERIFY(s.status().contains("Gehäuse"));
        s.importNames(0, write("d.xdc", "# nothing\n"));
        QVERIFY(s.status().contains("keine Pin-Zuordnungen"));
        s.importNames(0, write("e.txt", ""));
        s.importNames(7, write("f.qsf", ""));
        QCOMPARE(s.labels({first}), QStringList("main_en"));

        // The export uses the new names as well.
        s.exportVcd(QUrl::fromLocalFile(dir.filePath("a.vcd")));
        QFile vcd(dir.filePath("a.vcd"));
        QVERIFY(vcd.open(QIODevice::ReadOnly));
        const QByteArray text = vcd.readAll();
        QVERIFY(text.contains(" main_en_o "));
        QVERIFY(!text.contains("P3V3_EN"));
    }

    void choosesPackage()
    {
        Session s;
        s.openDemo();
        QTRY_COMPARE(s.state(), "running");
        const auto device = [](Session &x) { return x.devices()[0].toMap(); };
        const auto number = [](Session &x) { return x.waves()->data(x.waves()->index(0), WaveModel::NumberRole).toString(); };
        QCOMPARE(device(s)["packages"].toStringList(), QStringList({"BGA", "QFP"}));
        QCOMPARE(device(s)["package"].toString(), "QFP");
        QCOMPARE(number(s), "2");
        QTRY_VERIFY(s.endTime() > 0.3);

        // Names for the other package are refused until it is selected.
        QTemporaryDir dir;
        QFile f(dir.filePath("a.qsf"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("set_location_assignment PIN_A2 -to main_en\n");
        f.close();
        const QUrl names = QUrl::fromLocalFile(f.fileName());
        s.importNames(0, names);
        QVERIFY2(s.status().contains("BGA"), qPrintable(s.status()));
        QCOMPARE(s.waves()->data(s.waves()->index(0), WaveModel::LabelRole).toString(), "P3V3_EN");

        const double before = s.endTime();
        s.setPackage(0, "nonsense");
        QCOMPARE(number(s), "2");
        s.setPackage(0, "BGA");
        QCOMPARE(device(s)["package"].toString(), "BGA");
        QCOMPARE(number(s), "A2");
        QVERIFY(s.endTime() >= before); // the recording is kept
        QCOMPARE(s.state(), "running");
        s.importNames(0, names);
        QCOMPARE(s.status(), "1 Namen übernommen");
        QCOMPARE(s.waves()->data(s.waves()->index(0), WaveModel::LabelRole).toString(), "main_en");

        const QUrl project = QUrl::fromLocalFile(dir.filePath("p.pprobe"));
        s.saveProject(project);
        Session t;
        t.loadProject(project);
        QTRY_COMPARE(t.projectName(), "p");
        QCOMPARE(device(t)["package"].toString(), "BGA");
        QCOMPARE(number(t), "A2");

        s.setPackage(0, "QFP");
        QVERIFY(s.status().contains("neu einlesen"));
        s.assignBsdl(0, QUrl::fromLocalFile(TEST_DATA "/alpha.bsd"));
        QCOMPARE(device(s)["package"].toString(), "QFP16");
    }

    void showsPackage()
    {
        Session s;
        PackageView view;
        view.setSize({900, 600});
        view.setSession(&s);
        view.setDevice(0);
        QVERIFY(!view.usable());
        s.openDemo();
        QTRY_COMPARE(s.state(), "running");
        QVERIFY(view.usable());
        QTRY_VERIFY(s.endTime() > 0.3);
        const auto hover = [&](const char *number) {
            const QPointF p = view.position(number);
            view.hover(p.x(), p.y());
        };
        hover("2"); // P3V3_EN
        QVERIFY2(view.info().contains("P3V3_EN") && view.info().contains("aus 0"), qPrintable(view.info()));
        QVERIFY(view.clickable());
        const int count = s.waves()->count();
        view.toggle();
        QCOMPARE(s.waves()->count(), count - 1);
        view.toggle();
        QCOMPARE(s.waves()->count(), count);
        hover("19"); // GND
        QVERIFY(!view.clickable());
        QVERIFY(view.info().contains("nicht beobachtbar"));
        view.toggle();
        QCOMPARE(s.waves()->count(), count);
        view.hover(-5, -5);
        QCOMPARE(view.info(), "");

        QImage image(900, 600, QImage::Format_RGB32);
        QPainter p(&image);
        s.setPackage(0, "BGA");
        hover("A2");
        QVERIFY(view.info().contains("P3V3_EN"));
        for (int shape = 0; shape < 5; ++shape) {
            s.setShape(0, shape);
            view.setSize({900, 600});
            view.paint(&p);
            view.setSize({50, 40});
            view.paint(&p);
        }
        s.setShape(0, 99);
        QCOMPARE(s.devices()[0].toMap()["shape"].toInt(), 4);
        hover("A2");
        s.closeAdapter(); // with a pin under the mouse
        QVERIFY(!view.usable());
        QCOMPARE(view.info(), "");
        view.paint(&p);
    }

    void reportsErrors()
    {
        Session s;
        s.openAdapter("nonsense", {}, 1e6);
        QVERIFY(s.status().contains("nonsense"));
        s.start();
        QCOMPARE(s.state(), "idle");
        QTemporaryDir dir;
        QFile f(dir.filePath("bad.pprobe"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{}");
        f.close();
        s.loadProject(QUrl::fromLocalFile(f.fileName()));
        QCOMPARE(s.state(), "idle");
        s.openDemo();
        QTRY_COMPARE(s.state(), "running");
        s.assignBsdl(0, QUrl::fromLocalFile(f.fileName()));
        QVERIFY(s.status().contains("nicht lesbar"));
        s.assignBsdl(0, QUrl::fromLocalFile(TEST_DATA "/alpha.bsd"));
        QCOMPARE(s.state(), "ready");
        QVERIFY(!s.devices()[0].toMap()["warning"].toString().isEmpty());
    }

    // Pulling the adapter keeps the recording; it goes on with the same chips.
    void waitsForTheAdapter()
    {
        struct Unplugged : properprobe::SimChain {
            explicit Unplugged(std::atomic<bool> &p) : plugged(p) {}
            void clock(const properprobe::Bits &tms, const properprobe::Bits &tdi, properprobe::Bits *tdo) override
            {
                if (!plugged)
                    throw properprobe::TransportError("adapter does not answer");
                SimChain::clock(tms, tdi, tdo);
            }
            std::atomic<bool> &plugged;
        };
        const auto alpha = std::make_shared<properprobe::Bsdl>(properprobe::loadBsdl(TEST_DATA "/alpha.bsd"));
        std::atomic<bool> plugged = true;
        std::atomic<int> opened = 0;
        QTemporaryDir dir;
        QVERIFY(QFile::copy(TEST_DATA "/alpha.bsd", dir.filePath("alpha.bsd")));
        Session s;
        s.setReconnecting(true);
        s.reconnectTimer_.setInterval(20);
        s.setSearchFolders({dir.filePath("missing"), dir.path()});
        s.connectChain("sim", {}, 1e6, "Sim", [&](Worker &) -> std::unique_ptr<properprobe::Transport> {
            if (!plugged)
                throw properprobe::TransportError("no such J-Link");
            ++opened;
            auto sim = std::make_unique<Unplugged>(plugged);
            auto &d = sim->add(alpha);
            if (opened == 2)
                d.idcode = 0x16410041; // another board
            return sim;
        });
        QTRY_COMPARE(s.state(), "ready");
        QCOMPARE(s.devices()[0].toMap()["name"].toString(), "ALPHA"); // from the second folder
        s.start();
        QTRY_VERIFY(s.endTime() > 0.05);
        s.setInstruction(0, "EXTEST");
        QTRY_COMPARE(s.devices()[0].toMap()["instruction"].toString(), "EXTEST");
        plugged = false;
        QTRY_COMPARE(s.state(), "unplugged");
        QVERIFY(s.running());
        QCOMPARE(s.devices()[0].toMap()["instruction"].toString(), "SAMPLE"); // never drives by itself again
        const double end = s.endTime();
        plugged = true;
        QTRY_VERIFY(opened >= 2);
        QTRY_COMPARE(s.state(), "running");
        QVERIFY(opened >= 3); // the other board was refused
        QTRY_VERIFY(s.endTime() > end);
        QVERIFY(s.beginTime() < end);
        plugged = false;
        QTRY_COMPARE(s.state(), "unplugged");
        s.stop();
        plugged = true;
        QTest::qWait(100);
        QCOMPARE(s.state(), "ready");
        QVERIFY(!s.running());
    }

    // An ARM debug port and the chip that belongs to it, as in an STM32.
    void refusesWrongBsdl()
    {
        const QString good = TEST_DATA "/alpha.bsd";
        const properprobe::Bsdl alpha = properprobe::loadBsdl(good.toStdString());
        Session s;
        s.connectChain("sim", {}, 1e6, "Sim", [&](Worker &) -> std::unique_ptr<properprobe::Transport> {
            auto sim = std::make_unique<properprobe::SimChain>();
            auto port = std::make_shared<properprobe::Bsdl>(alpha);
            sim->add(port).idcode = 0x3BA00477;
            sim->add(std::make_shared<properprobe::Bsdl>(alpha)).boundary = {1, 0, 1, 1, 0, 0, 1, 0, 1, 1};
            return sim;
        });
        QTRY_COMPARE(s.state(), "ready");
        QVERIFY(s.devices()[0].toMap()["debugPort"].toBool());
        QVERIFY(!s.devices()[1].toMap()["debugPort"].toBool());
        s.assignBsdl(0, QUrl::fromLocalFile(good)); // another IDCODE
        QVERIFY(!s.busy());
        QVERIFY(s.status().contains("gehört nicht zu Chip 0"));
        QVERIFY(s.devices()[0].toMap()["name"].toString().isEmpty());

        s.assignBsdl(1, QUrl::fromLocalFile(good));
        QTRY_VERIFY(!s.busy());
        QCOMPARE(s.devices()[1].toMap()["name"].toString(), "ALPHA");
        s.start();
        QTRY_COMPARE(s.state(), "running");
        QTRY_VERIFY(s.endTime() > 0);
        s.assignBsdl(1, QUrl::fromLocalFile(good));
        QVERIFY(s.status().contains("zuerst anhalten"));
        QVERIFY(s.running());
        s.stop();

        // The right IDCODE, but one cell more
        QFile f(good);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QString text = QString::fromUtf8(f.readAll());
        text.replace("ALPHA : entity is 10;\n  attribute BOUNDARY_REG", "ALPHA : entity is 11;\n  attribute BOUNDARY_REG");
        text.replace("controlr, 0)\";", "controlr, 0),\" &\n \"10 (BC_2, *, internal, X)\";");
        QVERIFY(text.contains("is 11;") && text.contains("10 (BC_2"));
        QTemporaryDir dir;
        QFile other(dir.filePath("longer.bsd"));
        QVERIFY(other.open(QIODevice::WriteOnly));
        other.write(text.toUtf8());
        other.close();
        s.assignBsdl(1, QUrl::fromLocalFile(other.fileName()));
        QTRY_VERIFY(!s.busy());
        QVERIFY2(s.status().contains("andere Zellenzahl"), qPrintable(s.status()));
        QCOMPARE(s.devices()[1].toMap()["file"].toString(), "alpha.bsd");
        s.start(); // goes on with the old file
        QTRY_COMPARE(s.state(), "running");
        QTest::qWait(100);
        QCOMPARE(s.state(), "running");
    }

    void showsJtagScans()
    {
        Session s;
        s.openDemo();
        QTRY_COMPARE(s.state(), "running");
        QTRY_VERIFY_WITH_TIMEOUT(s.endTime() > 1.0, 5000);
        int changes = 0, scans = 0;
        for (const QVariant &v : s.jtagLive()) {
            const QVariantMap e = v.toMap();
            QString joined;
            bool coloured = false;
            for (const QVariant &p : e["parts"].toList()) {
                joined += p.toMap()["text"].toString();
                coloured |= p.toMap()["changed"].toBool();
            }
            QCOMPARE(joined, e["tdo"].toString());
            if (e["mark"].toString().isEmpty())
                continue;
            ++scans;
            QCOMPARE(e["mark"].toString(), "ok");
            if (e["changed"].toBool()) {
                QVERIFY(coloured);
                ++changes;
            }
        }
        QVERIFY(scans > 30);
        QVERIFY(changes > 0);
    }

    void recordsBusAtPowerOn()
    {
        std::atomic<bool> power = true;
        struct { // the worker ends first, as in Session
            BusLog log{worker, [](int i) { return Survey::Pin{0, i}; }};
            Worker worker;
        } rig;
        Worker &w = rig.worker;
        BusLog &log = rig.log;
        auto owned = std::make_unique<I2cBoard>(power);
        I2cBoard *board = owned.get();
        w.post([&w, &owned, board] {
            w.open(std::move(owned));
            w.chain()->detect();
            w.chain()->assign(0, board->alpha_);
        });
        log.start(2, 3, true, 1, 4e6);
        QCOMPARE(log.state(), "off");
        QTest::qWait(300);
        QCOMPARE(log.state(), "off"); // still has power
        power = false;
        QTRY_COMPARE(log.state(), "on");
        power = true;
        QTRY_COMPARE(log.state(), "recording");
        QTest::qWait(100);
        power = false; // the supply bounces
        QTest::qWait(100);
        power = true;
        QTRY_COMPARE_WITH_TIMEOUT(log.state(), "idle", 20000);
        QVERIFY2(log.rows().size() > 2, qPrintable(log.message()));
        const QVariantMap r = log.rows()[1].toMap();
        QCOMPARE(r["address"].toString(), "0x50");
        QCOMPARE(r["action"].toString(), "lesen ab 0x29");
        QCOMPARE(r["hex"].toString(), "4B 17");
        QCOMPARE(r["text"].toString(), "K.");
        QCOMPARE(board->hz_.load(), 4e6); // the normal speed is back

        QTemporaryDir dir;
        QVERIFY(log.save(QUrl::fromLocalFile(dir.filePath("i2c.txt"))));
        QFile f(dir.filePath("i2c.txt"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(f.readAll().contains("0x50\tlesen ab 0x29\t4B 17\tK."));

        log.start(2, 3, true, 1, 4e6); // waits until it is cancelled
        log.cancel();
        QCOMPARE(log.state(), "idle");
    }

    // EXTEST, only after a request: single pins, buses, safe values, reset.
    void drivesPins()
    {
        Session s;
        s.openDemo();
        QTRY_COMPARE(s.state(), "running");
        const auto instruction = [&](int d) { return s.devices()[d].toMap()["instruction"].toString(); };
        QCOMPARE(instruction(0), "SAMPLE");
        const int fault = s.findPin("LED_FAULT");
        QVERIFY(fault >= 0);
        QCOMPARE(s.pins()->sourceModel()->index(fault, 0).data(PinModel::DrivableRole).toInt(), 0);
        s.drivePin(fault, "1"); // refused
        QVERIFY(s.status().contains("EXTEST"));

        s.setInstruction(0, "EXTEST");
        QTRY_COMPARE(instruction(0), "EXTEST");
        QCOMPARE(instruction(1), "SAMPLE");
        QCOMPARE(s.pins()->sourceModel()->index(fault, 0).data(PinModel::DrivableRole).toInt(), 2);
        s.drivePin(fault, "1");
        QTRY_COMPARE(s.pin(fault).level(true), properprobe::Level::High);
        s.drivePin(fault, "Z");
        QTRY_COMPARE(s.pin(fault).level(true), properprobe::Level::Z);
        s.drivePin(fault, "toggle");
        QTRY_VERIFY(s.pin(fault).level(true) != properprobe::Level::Z);

        // Bus of pins that are driven
        QList<int> en;
        for (const char *n : {"P3V3_EN", "P2V5_EN", "P1V8_EN", "P1V2_EN"})
            en << s.findPin(n);
        QVERIFY(s.addBus("EN", en, true));
        const int row = s.waves()->count() - 1;
        QCOMPARE(s.waves()->index(row).data(WaveModel::DrivableRole).toInt(), 2);
        QVERIFY(!s.driveBus(row, "1F")); // too wide
        QVERIFY(s.driveBus(row, "A"));
        QTRY_COMPARE(s.pin(en[0]).level(true), properprobe::Level::High);
        QTRY_COMPARE(s.pin(en[1]).level(true), properprobe::Level::Low);
        QTRY_COMPARE(s.pin(en[2]).level(true), properprobe::Level::High);
        QVERIFY(s.driveBus(row, "Z"));
        QTRY_COMPARE(s.pin(en[3]).level(true), properprobe::Level::Z);
        QCOMPARE(s.busHistory(row), QStringList({"Z", "A"}));

        // No quick sampling meanwhile
        s.watchLine(fault);
        QTest::qWait(200);
        QCOMPARE(s.lineReport()["seconds"].toDouble(), 0.0);

        s.driveAllZ(0);
        QTRY_COMPARE(s.pin(fault).level(true), properprobe::Level::Z);
        s.jtagReset();
        QCOMPARE(instruction(0), "SAMPLE");
        QCOMPARE(s.pins()->sourceModel()->index(fault, 0).data(PinModel::DrivableRole).toInt(), 0);
        // The chip drives its own values again.
        QTRY_VERIFY_WITH_TIMEOUT(s.pin(en[3]).level(true) != properprobe::Level::Z, 3000);

        s.setInstruction(1, "BYPASS");
        QTRY_COMPARE(instruction(1), "BYPASS");
        const int boot = s.findPin("BOOT_DONE");
        QTRY_COMPARE(s.pin(boot).level(true), properprobe::Level::Gap);
        s.setInstruction(1, "SAMPLE");
        QTRY_VERIFY(s.pin(boot).level(true) != properprobe::Level::Gap);
        s.closeAdapter();
    }

    void navigates()
    {
        Session s;
        WaveView view;
        view.setSize({800, 600});
        view.setSession(&s);
        s.openDemo();
        QTRY_VERIFY_WITH_TIMEOUT(s.endTime() > 3, 8000);
        s.stop();
        view.fit();

        // Edges of the clicked row
        int row = -1;
        for (int r = 0; r < s.waves()->count(); ++r)
            if (s.waves()->rows[size_t(r)].pin == s.findPin("P3V3_EN"))
                row = r;
        QVERIFY(row >= 0);
        view.placeCursor(1, WaveView::AxisHeight + row * 34 + 5, false);
        QCOMPARE(view.row(), row);
        QVERIFY(view.jumpEdge(true));
        const double edge = view.cursorA();
        QCOMPARE(s.capture().at(s.waves()->track(row), edge), properprobe::Level::High);
        QVERIFY(!view.jumpEdge(true) || view.cursorA() > edge);
        view.goTo(edge + 0.5);
        QVERIFY(view.jumpEdge(false));
        QCOMPARE(view.cursorA(), edge);
        view.setSpan(0.02);
        QCOMPARE(view.span(), 0.02);
        QVERIFY(view.start() < edge && edge < view.start() + 0.02);

        // Change counters
        const int fan = s.findPin("FAN_TACH");
        QVERIFY(s.pins()->sourceModel()->index(fan, 0).data(PinModel::CountRole).toULongLong() > 0);
        s.zeroChanges(fan);
        QCOMPARE(s.pins()->sourceModel()->index(fan, 0).data(PinModel::CountRole).toULongLong(), 0u);

        // Pins without a cell are listed, but cannot be shown.
        const int gnd = s.findPin("GND");
        QVERIFY(gnd >= 0);
        QVERIFY(s.pin(gnd).fixed());
        const int waves = s.waves()->count();
        s.toggleWave(gnd);
        s.toggleWatch(gnd);
        QCOMPARE(s.waves()->count(), waves);
        QVERIFY(!s.pin(gnd).watched);
        s.pins()->setText("GND");
        QCOMPARE(s.pins()->count(), 2);
        QCOMPARE(s.pins()->usable(), 0);
        s.pins()->setText("");

        const QVariantMap d = s.deviceDetails(0);
        QCOMPARE(d["name"].toString(), "DEMO_SEQ");
        QCOMPARE(d["fixed"].toInt(), 1);
        QVERIFY(d["instructions"].toStringList().join(" ").contains("EXTEST"));

        QTemporaryDir dir;
        s.saveTrace(QUrl::fromLocalFile(dir.filePath("jtag.txt")));
        QFile f(dir.filePath("jtag.txt"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(f.readAll().contains("TDO"));

        // Detecting the chain again keeps names and waves.
        s.rename(fan, "LUEFTER");
        s.rescan();
        QTRY_COMPARE(s.status(), "Kette neu eingelesen");
        QCOMPARE(s.pinLabel(s.findPin("LUEFTER")), "LUEFTER");
        QCOMPARE(s.waves()->count(), waves);
    }

    void processorControl()
    {
        FakeStm32 *chip = nullptr;
        std::vector<Device> devices(2);
        devices[0].idcode = 0x3ba00477, devices[0].irLength = 4;
        devices[1].idcode = 0x16410041, devices[1].irLength = 5;
        Worker worker;
        Danger d(worker, [&] { return devices; });
        const auto connectChip = [&] {
            auto t = std::make_unique<FakeStm32>();
            chip = t.get();
            chip->memory = {{0xe0042000, 0x20036410}, {0xe0042004, 0}, {0x4002201c, 0x03fffffc}, {0x40022020, 0xffffffff}, {0x1ffff7e0, 0xffff0080}};
            worker.post([&worker, p = t.release()] {
                worker.open(std::unique_ptr<Transport>(p));
                worker.chain()->detect();
                worker.chain()->setIrLength(0, 4);
                worker.chain()->setIrLength(1, 5);
            });
        };
        const auto inWorker = [&](std::function<void()> f) {
            std::atomic<bool> done = false;
            worker.post([&] { f(); done = true; });
            QTRY_VERIFY(done);
        };
        connectChip();
        QVERIFY(d.available());

        d.halt(); // locked
        QVERIFY(!d.busy());
        inWorker([&] { QCOMPARE(chip->writesToMemory, 0); });

        QCOMPARE(d.state(), "unknown");
        d.setUnlocked(true);
        QTRY_COMPARE(d.state(), "off");
        inWorker([&] { QCOMPARE(chip->writesToMemory, 0); }); // only looked
        d.halt();
        QTRY_COMPARE(d.state(), "halted");
        QCOMPARE(d.registers().size(), 17);
        d.setUnlocked(false); // not while the processor stands still
        QVERIFY(d.unlocked());
        d.resume();
        QTRY_COMPARE(d.state(), "off");
        inWorker([&] { QVERIFY(!chip->halted && !chip->debug); });

        QTemporaryDir dir;
        const auto write = [&](const QString &name, uint32_t entry) {
            QFile f(dir.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            QByteArray b;
            for (uint32_t w : {0x20005000u, entry, 0xe7fee7feu, 0u})
                for (int i = 0; i < 4; ++i)
                    b.append(char(w >> (8 * i)));
            f.write(b);
        };
        write("flash.bin", 0x08000101);
        write("ram.bin", 0x20000009);
        d.openFile(QUrl::fromLocalFile(dir.filePath("flash.bin")));
        QVERIFY(!d.fileUsable());
        d.openFile(QUrl::fromLocalFile(dir.filePath("ram.bin")));
        QVERIFY(d.fileUsable());

        inWorker([&] { chip->badRam = false; chip->locked = true; chip->memory[0x4002201c] = 0x03fffffe; });
        const int resets = chip->resets;
        for (int i = 0; i < 3; ++i) {
            i == 0 ? d.runFile() : i == 1 ? d.halt() : d.restart();
            QTRY_VERIFY(!d.busy());
            QCOMPARE(d.state(), "off");
            QVERIFY(d.message().contains("RDP"));
            inWorker([&] { QVERIFY(!chip->halted); QCOMPARE(chip->resets, resets); });
        }
        inWorker([&] { chip->locked = false; chip->memory[0x4002201c] = 0x03fffffc; });

        d.runFile();
        QTRY_COMPARE(d.state(), "ram");
        inWorker([&] { chip->halted = true; }); // a breakpoint
        QTRY_COMPARE(d.state(), "ramHalted");
        d.resume();
        QTRY_COMPARE(d.state(), "ram");
        inWorker([&] { chip->reset(); }); // on its own
        QTRY_COMPARE(d.state(), "off");
        inWorker([&] { QVERIFY(!chip->debug); });

        // Disconnecting lets the processor go on.
        d.halt();
        QTRY_COMPARE(d.state(), "halted");
        std::atomic<int> after = -1;
        inWorker([&] { chip->after = &after; });
        worker.post([&] { worker.close(); });
        d.disconnected();
        QCOMPARE(d.state(), "unknown");
        QVERIFY(!d.unlocked());
        QTRY_COMPARE(after.load(), 0);

        // After connecting again, what runs is found out by unlocking.
        const auto unlockWith = [&](std::function<void()> prepare) {
            worker.post([&] { worker.close(); });
            d.disconnected();
            connectChip();
            inWorker(prepare);
            d.setUnlocked(true);
            QTRY_VERIFY(!d.busy());
        };
        const auto program = [&](uint32_t entry) { return [&, entry] { chip->vectors = 0x20000000; chip->memory[0x20000004] = entry; }; };
        unlockWith(program(0x20000009));
        QCOMPARE(d.state(), "ram");
        QVERIFY(d.active());
        QTest::qWait(1200); // still so after a look at the chip
        QCOMPARE(d.state(), "ram");
        inWorker([&] { QVERIFY(!chip->halted); QCOMPARE(chip->resets, 0); });
        inWorker([&] { chip->reset(); });
        QTRY_COMPARE(d.state(), "off");
        unlockWith(program(0x08000101)); // only its table is in RAM
        QCOMPARE(d.state(), "off");
        unlockWith([&] { chip->debug = chip->halted = true; });
        QCOMPARE(d.state(), "halted");
        QCOMPARE(d.registers().size(), 17);
        unlockWith([&] { chip->locked = true; chip->memory[0x4002201c] = 0x03fffffe; });
        QCOMPARE(d.state(), "unknown");
        QVERIFY(d.message().contains("RDP"));
        QVERIFY(!d.active());
    }

    // The pins change their use while the program starts.
    void pinRoles()
    {
        FakeStm32 *chip = nullptr;
        std::vector<Device> devices(2);
        devices[0].idcode = 0x3ba00477, devices[0].irLength = 4;
        devices[1].idcode = 0x16410041, devices[1].irLength = 5;
        Worker worker;
        PinRoles r(worker, [&] { return devices; });
        auto t = std::make_unique<FakeStm32>();
        chip = t.get();
        chip->memory = {{0xe0042000, 0x20036410}, {0x4002201c, 0x03fffffe}, {0x40022020, 0xffffffff}, {0x1ffff7e0, 0xffff0080},
                        {0x40021004, 0}, {0x40021018, 1 << 2 | 1 << 14}, {0x4002101c, 0}, {0x4001380c, 0x200c},
                        {0x40010800, 0x44444444}, {0x40010804, 0x444444b4}, {0x40010808, 0}, {0x4001080c, 0}};
        worker.post([&worker, p = t.release()] {
            worker.open(std::unique_ptr<Transport>(p));
            worker.chain()->detect();
            worker.chain()->setIrLength(0, 4);
            worker.chain()->setIrLength(1, 5);
            auto b = std::make_shared<Bsdl>(); // just enough to be sampled
            b->irLength = 5;
            b->boundaryLength = 1;
            b->cells.resize(1);
            b->opcodes["SAMPLE"] = {"00010"};
            worker.chain()->assign(1, b);
        });
        QVERIFY(r.available());
        r.start(); // read protection
        QTRY_VERIFY(!r.busy());
        QVERIFY(!r.on());
        QVERIFY(r.message().contains("RDP"));
        worker.post([&] { chip->memory[0x4002201c] = 0x03fffffc; });
        r.start();
        QTRY_VERIFY(r.on());
        QVERIFY(r.message().isEmpty());
        QCOMPARE(r.at(1, "PA9", -1)->function, "USART1_TX");
        QVERIFY(!r.at(0, "PA9", -1));

        worker.setRunning(true);
        QTest::qWait(400);
        QCOMPARE(r.changes(), 0);
        worker.post([&] { chip->memory[0x40010804] = 0x44444434; }); // now an output
        QTRY_COMPARE(r.changes(), 1);
        QCOMPARE(r.at(1, "PA9", -1)->kind, PinUse::Output);
        QCOMPARE(r.at(1, "PA9", 0)->function, "USART1_TX");
        const auto h = r.history(1, "PA9");
        QCOMPARE(h.size(), 2u);
        QVERIFY(h[1].first > 0.2);
        QCOMPARE(r.history(1, "PA0").size(), 1u);
        r.cleared();
        QCOMPARE(r.changes(), 0);
        QCOMPARE(r.at(1, "PA9", 0)->kind, PinUse::Output);
        r.stop();
        QVERIFY(!r.at(1, "PA9", -1));
        worker.post([&] { QCOMPARE(chip->writesToMemory, 0); });
        worker.setRunning(false);
    }

    void firmwareUpdate()
    {
        FirmwareUpdate u;
        QTemporaryDir dir;
        const auto file = [&](const QByteArray &b) {
            QFile f(dir.filePath("f.bin"));
            if (f.open(QIODevice::WriteOnly))
                f.write(b);
            f.close();
            u.openFile(QUrl::fromLocalFile(f.fileName()));
        };
        const QVariantMap device{{"kind", "jtagulator"}, {"port", "x"}, {"serial", ""}}, husky{{"kind", "husky"}};
        int written = 0;
        std::exception_ptr fault;
        u.setWriter([&](const QVariantMap &d, const FirmwareFile &f, const FirmwareProgress &p, bool trialOnly) {
            ++written;
            QCOMPARE(trialOnly, u.trial());
            p(FirmwareStep::Write, 0.5);
            if (fault)
                std::rethrow_exception(fault);
            QCOMPARE(d["port"].toString(), "x");
            QCOMPARE(f.version, "9.9");
        });
        file("nothing");
        QVERIFY(u.fileKind().isEmpty());
        QVERIFY(!u.fileInfo().isEmpty());
        u.start(device);
        QVERIFY(!u.busy());

        QByteArray b("JTAGulator FW 9.9\r\n");
        b.resize(32768, 0);
        uint8_t sum = 0;
        for (const char c : b)
            sum = uint8_t(sum + uint8_t(c));
        b[32767] = char(-sum);
        file(b);
        QCOMPARE(u.fileKind(), "jtagulator");
        QVERIFY(u.fileInfo().contains("9.9"));
        u.start(husky); // the file is for another device
        QVERIFY(!u.busy());
        u.start(device);
        QVERIFY(u.busy());
        u.start(device); // ignored
        QTRY_VERIFY(!u.busy());
        QCOMPARE(written, 1);
        QVERIFY(u.done());
        QVERIFY(u.message().isEmpty());
        QVERIFY(!u.trial());
        u.start(device, true);
        QTRY_VERIFY(!u.busy());
        QVERIFY(u.done() && u.trial());
        QCOMPARE(written, 2);
        fault = std::make_exception_ptr(FirmwareError(FirmwareError::Kind::TrialFailed, "x"));
        u.start(device);
        QTRY_VERIFY(!u.busy());
        QVERIFY(!u.done());
        QVERIFY(u.message().contains("RAM"));
    }

    void pinSearch()
    {
        PinSearch p;
        int noise = 0;
        bool silent = false;
        std::vector<uint32_t> ids{0x3ba00477, 0x16410041};
        p.setOpener([&](const QString &) {
            auto s = std::make_unique<SimJtagulator>();
            s->noise = noise;
            s->silent = silent;
            s->ids = ids;
            return s;
        });
        QVERIFY(p.ports().size() >= 1);
        const auto run = [&](int last) {
            p.start("x", 3.3, 0, last);
            QVERIFY(p.busy());
            p.start("x", 3.3, 0, last); // ignored
            QTRY_VERIFY_WITH_TIMEOUT(!p.busy(), 20000);
        };
        run(23);
        QVERIFY(p.done());
        QCOMPARE(p.firmware(), "1.12");
        QCOMPARE(p.results().size(), 1);
        QVariantMap r = p.results()[0].toMap();
        QCOMPARE(r["tdi"].toInt(), 2);
        QCOMPARE(r["tdo"].toInt(), 9);
        QCOMPARE(r["tck"].toInt(), 6);
        QCOMPARE(r["tms"].toInt(), 13);
        QVERIFY(r["reliable"].toBool());
        QCOMPARE(r["ids"].toList()[1].toMap()["id"].toString(), "0x16410041");
        QCOMPARE(r["ids"].toList()[1].toMap()["text"].toString(), "STMicroelectronics");

        noise = 3;
        run(23);
        QCOMPARE(p.results().size(), 1);
        r = p.results()[0].toMap();
        QVERIFY(!r["reliable"].toBool());
        QCOMPARE(r["ids"].toList()[0].toMap()["id"].toString(), "0x3BA00477");
        QVERIFY(r["ids"].toList()[0].toMap()["votes"].toInt() < 10);

        run(5); // not on these channels
        QVERIFY(p.done());
        QVERIFY(p.results().isEmpty());

        p.start("x", 3.3, 0, 23);
        p.cancel();
        QTRY_VERIFY(!p.busy());
        QVERIFY(!p.done());
        QCOMPARE(p.message(), "Suche abgebrochen");

        noise = 0;
        const auto other = [&](const QString &kind) {
            p.start("x", 3.3, 0, 13, kind);
            QTRY_VERIFY_WITH_TIMEOUT(!p.busy(), 20000);
            QVERIFY(p.done());
            QCOMPARE(p.kind(), kind);
            QCOMPARE(p.results().size(), 1);
        };
        other("bypass");
        QCOMPARE(p.results()[0].toMap()["tdi"].toInt(), 2);
        QCOMPARE(p.results()[0].toMap()["ids"].toList().size(), 2);
        ids.clear();
        other("bypass");
        r = p.results()[0].toMap();
        QCOMPARE(r["chips"].toInt(), 1);
        QCOMPARE(r["passed"].toInt(), 10);
        QVERIFY(r["reliable"].toBool());
        other("swd");
        r = p.results()[0].toMap();
        QCOMPARE(r["swclk"].toInt(), 6);
        QCOMPARE(r["swdio"].toInt(), 13);
        QVERIFY(r["reliable"].toBool());
        QCOMPARE(r["ids"].toList()[0].toMap()["text"].toString(), "ARM-Debug-Anschluss");

        p.start("x", 3.3, 16, 19, "uart");
        QTRY_VERIFY_WITH_TIMEOUT(!p.busy(), 30000);
        QCOMPARE(p.results().size(), 1);
        r = p.results()[0].toMap();
        QCOMPARE(r["txd"].toInt(), 16);
        QCOMPARE(r["rxd"].toInt(), 19);
        QCOMPARE(r["baud"].toInt(), 115200);
        QVERIFY(r["sample"].toString().contains("uptime"));
        QVERIFY(r["reliable"].toBool());
        QString heard;
        connect(&p, &PinSearch::received, this, [&](const QString &t) { heard += t; });
        p.openTerminal(7); // there is none
        QVERIFY(!p.busy());
        p.openTerminal(0);
        QTRY_VERIFY(p.terminal());
        p.send("abc\r");
        QTRY_VERIFY(heard.contains("abc\nlogin: "));
        p.cancel();
        QTRY_VERIFY_WITH_TIMEOUT(!p.busy(), 10000);
        QVERIFY(!p.terminal());
        QVERIFY(p.done()); // the result stays
        QCOMPARE(p.results().size(), 1);
        QVERIFY(p.message().isEmpty());

        silent = true;
        run(23);
        QVERIFY(!p.done());
        QVERIFY(p.message().contains("JTAGulator"));

        SimBlueTag::State pico;
        p.setOpener([&](const QString &) { return std::make_unique<SimBlueTag>(pico); });
        const auto withPico = [&](int last, const QString &kind) {
            p.start("/dev/ttyACM9", 3.3, 0, last, kind);
            QTRY_VERIFY_WITH_TIMEOUT(!p.busy(), 10000);
        };
        withPico(3, "jtag");
        QCOMPARE(p.firmware(), "2.1.2");
        QCOMPARE(p.results().size(), 1);
        r = p.results()[0].toMap();
        QCOMPARE(r["tdo"].toInt(), 3);
        QCOMPARE(r["reads"].toInt(), 3);
        QVERIFY(r["reliable"].toBool());
        QCOMPARE(p.address(0), "2,3,1,0");
        QCOMPARE(p.adapter(), "bluetag");
        withPico(3, "swd");
        QCOMPARE(p.results()[0].toMap()["swclk"].toInt(), 1);
        withPico(7, "uart");
        QVERIFY(p.message().contains("Firmware"));
        pico.corrected = true;
        withPico(7, "uart");
        QCOMPARE(p.results()[0].toMap()["rxd"].toInt(), 5);
        p.openTerminal(0);
        QTRY_VERIFY(p.terminal());
        p.cancel();
        QTRY_VERIFY(!p.busy());
        pico.corrected = false;
        pico.pins.tms = 8;
        withPico(3, "jtag");
        QVERIFY(p.done());
        QVERIFY(p.results().isEmpty());
        pico.mode = "adapter";
        withPico(3, "jtag");
        QVERIFY(!p.done());
        QVERIFY(p.message().contains("Adapter"));
    }

    // The windows must hear of the chip once its file has settled the lengths.
    void chipBecomesUsable()
    {
        QFile alpha(TEST_DATA "/alpha.bsd");
        QVERIFY(alpha.open(QIODevice::ReadOnly));
        const QByteArray text = alpha.readAll().replace("\"0010000010100001\" & \"00001101110\"", "\"0110010000010000\" & \"00000100000\"");
        QTemporaryDir dir;
        QFile f(dir.filePath("stm32.bsd"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(text);
        f.close();
        const auto bsdl = std::make_shared<properprobe::Bsdl>(properprobe::loadBsdl(f.fileName().toStdString()));
        Session s;
        s.connectChain("sim", {}, 1e6, "Sim", [&](Worker &) -> std::unique_ptr<properprobe::Transport> {
            auto sim = std::make_unique<properprobe::SimChain>();
            sim->add(bsdl).idcode = 0x3BA00477;
            sim->add(bsdl).idcode = 0x16410041;
            return sim;
        });
        QTRY_COMPARE(s.state(), "ready");
        auto *q = qobject_cast<Queries *>(s.queries());
        auto *d = qobject_cast<Danger *>(s.danger());
        bool query = false, danger = false; // what a window shows
        connect(q, &Queries::changed, this, [&] { query = q->available(); });
        connect(d, &Danger::changed, this, [&] { danger = d->available(); });
        s.assignBsdl(1, QUrl::fromLocalFile(f.fileName()));
        QTRY_VERIFY(danger);
        QVERIFY(query);
        disconnect(q, nullptr, this, nullptr);
        disconnect(d, nullptr, this, nullptr);
    }

    // The real window lists all parts of the memory over its full width.
    void memoryMapIsShown()
    {
        QTemporaryDir dir;
        for (const QString &name : QDir(QML_DIR).entryList({"*.qml"}))
            QVERIFY(QFile::copy(QML_DIR "/" + name, dir.filePath(name)));
        QFile types(dir.filePath("qmldir"));
        QVERIFY(types.open(QIODevice::WriteOnly));
        types.write("singleton Pm5 1.0 Pm5.qml\n");
        types.close();

        std::vector<Device> devices(2);
        devices[0].idcode = 0x3ba00477, devices[0].irLength = 4;
        devices[1].idcode = 0x16410041, devices[1].irLength = 5;
        Worker worker;
        Queries q(worker, [&] { return devices; });
        worker.post([&worker] {
            auto chip = std::make_unique<FakeStm32>();
            chip->memory = {{0xe0042000, 0x20036410}, {0x4002201c, 0x03fffffc}, {0x40022020, 0xffffffff}, {0x1ffff7e0, 0xffff0080},
                            {0x1ffff800, 0x00ff5aa5}, {0x1ffff804, 0xffffffff}, {0x1ffff808, 0xffffffff}, {0x1ffff80c, 0xffffffff}};
            worker.open(std::move(chip));
            worker.chain()->detect();
            worker.chain()->setIrLength(0, 4);
            worker.chain()->setIrLength(1, 5);
        });
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("session", QVariantMap{{"queries", QVariant::fromValue<QObject *>(&q)}});
        engine.load(QUrl::fromLocalFile(dir.filePath("QueryWindow.qml")));
        QCOMPARE(engine.rootObjects().size(), 1);
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->show();
        const std::function<int(QQuickItem *)> rows = [&](QQuickItem *item) {
            int n = item->objectName() == "region" && item->isVisible() && item->width() > window->width() / 2;
            for (QQuickItem *child : item->childItems())
                n += rows(child);
            return n;
        };
        // Visible at once, without any access to the chip.
        QCOMPARE(q.regions().size(), 6);
        QTRY_COMPARE(rows(window->contentItem()), 6);
        QCOMPARE(q.protection(), "unknown");
        QCOMPARE(q.regions()[0].toMap()["size"].toInt(), 0);
        QVERIFY(!q.regions()[0].toMap()["known"].toBool());
        q.check();
        QTRY_COMPARE(q.protection(), "off");
        QCOMPARE(q.regions()[0].toMap()["size"].toInt(), 128 * 1024);
        QTRY_COMPARE(rows(window->contentItem()), 6);

        // Reading a part first checks the chip, then reads on its own.
        q.reset();
        QCOMPARE(q.regions()[2].toMap()["address"].toUInt(), 0x1ffff800u);
        q.dump(2);
        QTRY_VERIFY(q.dumpRows() > 0 || !q.message().isEmpty());
        QCOMPARE(q.message(), QString());
        QCOMPARE(q.dumpRows(), 1);
        QTRY_VERIFY(!q.busy());
        QCOMPARE(q.protection(), "off");

        // With read protection the flash stays closed.
        worker.post([&worker] {
            auto chip = std::make_unique<FakeStm32>();
            chip->memory = {{0xe0042000, 0x20036410}, {0x4002201c, 0x03fffffe}, {0x40022020, 0xffffffff}, {0x1ffff7e0, 0xffff0080}};
            worker.open(std::move(chip));
            worker.chain()->detect();
            worker.chain()->setIrLength(0, 4);
            worker.chain()->setIrLength(1, 5);
        });
        q.reset();
        q.dump(0);
        QTRY_COMPARE(q.protection(), "on");
        QVERIFY(!q.busy());
        QCOMPARE(q.dumpRows(), 0);
        QVERIFY(!q.regions()[0].toMap()["readable"].toBool());
    }

    // A cursor ahead of the recording shows values as soon as it gets there.
    void cursorAheadOfRecording()
    {
        Session s;
        s.openDemo();
        QTRY_COMPARE(s.state(), "running");
        QTRY_VERIFY(s.waves()->count() > 0 && s.capture().end() > 0);
        const auto value = [&] { return s.waves()->data(s.waves()->index(0), WaveModel::ValueRole).toString(); };
        QString shown; // what the interface has read last
        connect(s.waves(), &QAbstractItemModel::dataChanged, this, [&](const QModelIndex &, const QModelIndex &, const QList<int> &roles) {
            if (roles.isEmpty() || roles.contains(WaveModel::ValueRole))
                shown = value();
        });
        const double t = s.capture().end() + 0.4;
        s.setValueTime(t);
        QCOMPARE(shown, "–");
        QTRY_VERIFY(s.capture().end() > t + 0.1);
        QVERIFY(shown == "0" || shown == "1" || shown == "Z");
        QCOMPARE(shown, value());
    }

    // Opening and closing in quick succession must not hang or crash.
    void quickShutdown()
    {
        for (int i = 0; i < 20; ++i) {
            Session s;
            s.openDemo();
            QTest::qWait(i * 3);
            if (i % 2)
                s.closeAdapter();
        }
    }
};

QTEST_MAIN(GuiTest)
#include "test_gui.moc"
