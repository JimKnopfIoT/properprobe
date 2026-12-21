// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "items.h"
#include "packageview.h"
#include "simchain.h"

#include <cmath>

#include <QPainter>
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
