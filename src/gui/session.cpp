// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "session.h"

#include "adapters.h"
#include "demoboard.h"
#include "match.h"
#include "package.h"
#include "pinnames.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

#include <algorithm>
#include <map>
#include <sstream>

using namespace properprobe;

namespace {

QString hex(uint32_t v) { return "0x" + QString::number(v, 16).rightJustified(8, '0').toUpper(); }

QString manufacturer(uint32_t idcode)
{
    switch ((idcode >> 1) & 0x7ff) { // JEDEC JEP106
    case 0x017: return "Texas Instruments";
    case 0x020: return "STMicroelectronics";
    case 0x021: return "Lattice";
    case 0x049: return "Xilinx / AMD";
    case 0x06e: return "Altera / Intel";
    case 0x23b: return "ARM";
    }
    return {};
}

// The core reports in plain English; gives a clearer text in the chosen language.
QString readable(const std::string &s)
{
    static const std::pair<const char *, const char *> table[] = {
        {"TDO is always 0", QT_TRANSLATE_NOOP("Session", "TDO ist immer 0: Board ohne Strom oder TDO nicht verbunden")},
        {"TDO is always 1", QT_TRANSLATE_NOOP("Session", "TDO ist immer 1: kein Chip antwortet")},
        {"no end of chain", QT_TRANSLATE_NOOP("Session", "Kein Ende der Kette gefunden, Signale vermutlich gestört")},
        {"unexpected data after", QT_TRANSLATE_NOOP("Session", "Störungen auf der Kette, TCK verringern oder Kabel prüfen")},
        {"a device reset its TAP", QT_TRANSLATE_NOOP("Session", "Ein Chip hat sich zurückgesetzt, SAMPLE wurde neu geladen")},
        {"IR lengths add up", QT_TRANSLATE_NOOP("Session", "IR-Längen passen nicht zur Kette: falsche BSDL-Datei?")},
        {"IR length of device", QT_TRANSLATE_NOOP("Session", "Für mehrere Chips fehlt die BSDL-Datei")},
        {"no device with a usable", QT_TRANSLATE_NOOP("Session", "Noch keinem Chip ist eine BSDL-Datei zugeordnet")},
        {"adapter does not answer", QT_TRANSLATE_NOOP("Session", "Der Adapter antwortet nicht")},
        {"target has no supply", QT_TRANSLATE_NOOP("Session", "Das Board hat keine Spannung (VTref am J-Link)")},
        {"no such J-Link", QT_TRANSLATE_NOOP("Session", "Dieser J-Link ist nicht angeschlossen")},
        {"chain changed", QT_TRANSLATE_NOOP("Session", "Die Kette hat sich geändert")},
    };
    for (const auto &[start, text] : table)
        if (s.rfind(start, 0) == 0)
            return Session::tr(text);
    return QString::fromStdString(s);
}

struct BsdlFiles {
    BsdlList bsdl;
    QStringList names;
};

// All files in the folder whose IDCODE fits, sorted by name.
BsdlFiles findBsdl(const QString &folder, uint32_t idcode)
{
    std::map<QString, std::shared_ptr<const Bsdl>> found;
    QDirIterator it(folder, {"*.bsd", "*.bsdl", "*.bsm"}, QDir::Files, QDirIterator::Subdirectories);
    for (int n = 0; it.hasNext() && n < 5000; ++n) {
        const QString f = it.next();
        try {
            auto b = std::make_shared<Bsdl>(loadBsdl(QFile::encodeName(f).toStdString()));
            if (b->matchesIdcode(idcode))
                found[f] = b;
        } catch (const BsdlError &) { // other files in the folder do not matter
        }
    }
    BsdlFiles out;
    for (const auto &[name, b] : found) {
        out.bsdl.push_back(b);
        out.names << name;
    }
    return out;
}

} // namespace

Session::Session(QObject *parent)
    : QObject(parent), pinFilter_(&model_, false, this), watchFilter_(&model_, true, this), waves_(&model_, this)
{
    model_.capture = &capture_;
    model_.inWaves = [this](int pin) { return waves_.hasPin(pin); };
    connect(&waves_, &WaveModel::triggersChanged, this, &Session::triggerChanged);
    timer_.setInterval(33);
    connect(&timer_, &QTimer::timeout, this, &Session::tick);
    worker_.setSurveying(surveying());
    setStatus(tr("Bereit"));
}

void Session::languageChanged()
{
    if (state_ == "idle" && !busy_)
        setStatus(tr("Bereit"));
    emit devicesChanged();
}

void Session::setStatus(const QString &s)
{
    if (s == status_)
        return;
    status_ = s;
    emit statusChanged();
}

QVariantList Session::devices() const
{
    QVariantList l;
    for (const DeviceInfo &d : devices_) {
        QStringList packages;
        if (d.bsdl)
            for (const auto &[name, pins] : d.bsdl->packages)
                packages << QString::fromStdString(name);
        l << QVariantMap{{"packages", packages}, {"shape", d.shape},
                         {"package", d.bsdl ? QString::fromStdString(choosePackage(*d.bsdl, d.package.toStdString())) : QString()},
                         {"idcode", d.idcode ? hex(*d.idcode) : tr("ohne IDCODE")},
                         {"maker", d.idcode ? manufacturer(*d.idcode) : QString()},
                         {"irLength", d.irLength},
                         {"debugPort", d.idcode && isArmDebugPort(*d.idcode)},
                         {"name", d.bsdl ? QString::fromStdString(d.bsdl->entity) : QString()},
                         {"file", QFileInfo(d.file).fileName()},
                         {"warning", d.bsdl && d.idcode && !d.bsdl->idcodes.empty() && !d.bsdl->matchesIdcode(*d.idcode)
                                         ? tr("IDCODE passt nicht zur BSDL-Datei")
                                         : QString()}};
    }
    return l;
}

void Session::refreshAdapters()
{
    adapters_.clear();
    try {
        for (const auto &d : listAdapters())
            adapters_ << QVariantMap{{"id", QString::fromStdString(d.type.id)},
                                     {"name", QString::fromStdString(d.type.name)},
                                     {"serial", QString::fromStdString(d.serial)}};
    } catch (const TransportError &e) {
        setStatus(readable(e.what()));
    }
    emit adaptersChanged();
}

void Session::connectChain(const QString &id, const QString &serial, double frequency, const QString &name, Opener open)
{
    if (busy_)
        return;
    closeAdapter();
    busy_ = true;
    adapterId_ = id;
    serial_ = serial;
    frequency_ = frequency;
    adapterName_ = name;
    setStatus(tr("Suche Kette …"));
    emit stateChanged();
    const QString folder = bsdlFolder();
    worker_.post([=, this] {
        std::vector<DeviceInfo> found;
        QString error, note;
        try {
            worker_.open(open(worker_));
            worker_.chain()->detect();
            std::vector<BsdlList> lists;
            std::vector<QStringList> names;
            for (const Device &d : worker_.chain()->devices()) {
                DeviceInfo i;
                i.idcode = d.idcode;
                found.push_back(std::move(i));
                const BsdlFiles f = d.idcode && !folder.isEmpty() ? findBsdl(folder, *d.idcode) : BsdlFiles{};
                lists.push_back(f.bsdl);
                names.push_back(f.names);
            }
            const auto matches = matchBsdl(*worker_.chain(), lists);
            for (size_t i = 0; i < matches.size(); ++i) {
                const BsdlMatch &m = matches[i];
                if (m.index >= 0) {
                    found[i].bsdl = lists[i][size_t(m.index)];
                    found[i].file = names[i][m.index];
                }
                if (m.status == MatchStatus::Several)
                    note = tr("Chip %1: mehrere BSDL-Dateien passen, bitte das Gehäuse prüfen").arg(i);
                else if (m.status == MatchStatus::Wrong)
                    note = tr("Chip %1: BSDL-Datei passt nicht, der Chip hat eine andere Zellenzahl").arg(i);
                else if (m.status == MatchStatus::Conflict)
                    note = tr("Chip %1: BSDL-Dateien widersprechen sich, bitte selbst wählen").arg(i);
            }
        } catch (const std::exception &e) {
            error = readable(e.what());
            worker_.close();
        }
        QMetaObject::invokeMethod(this, [=, this] {
            busy_ = false;
            if (!error.isEmpty()) {
                adapterId_.clear();
                adapterName_.clear();
                pending_ = {};
                state_ = "idle";
                setStatus(error);
                emit stateChanged();
                return;
            }
            state_ = "ready";
            timer_.start();
            setStatus(tr("%n Chip(s) gefunden", nullptr, int(found.size())).replace("(s)", found.size() == 1 ? "" : "s")
                      + (note.isEmpty() ? QString() : "  ·  " + note));
            auto devices = found;
            if (demo())
                for (size_t i = 0; i < devices.size(); ++i) {
                    static const DemoBoard board;
                    devices[i].bsdl = board.bsdl()[i];
                    devices[i].file.clear();
                }
            setDevices(std::move(devices));
            emit stateChanged();
            if (!pending_.isEmpty())
                applyProject();
            else if (demo()) {
                for (int i = 0; i < int(model_.pins.size()); ++i) {
                    const QString n = model_.pins[size_t(i)].label();
                    if (PinFilter::matches(n, "P*_EN|P*_OK|CLK_LOCKED|SOC_RESET_N|LED_FAULT|BOOT_DONE|SPI_C*|IRQ_N"))
                        waves_.addPin(i);
                    model_.pins[size_t(i)].watched = PinFilter::matches(n, "FAN_TACH|IRQ_N|SPI_CLK|LED_FAULT");
                }
                for (int r = 0; r < waves_.count(); ++r)
                    if (model_.pins[size_t(waves_.rows[size_t(r)].pin)].label() == "SOC_RESET_N")
                        waves_.setTrigger(r, int(TriggerKind::Rising));
                QList<int> post;
                for (int i = 0; i < int(model_.pins.size()); ++i)
                    if (model_.pins[size_t(i)].label().startsWith("POST"))
                        post << i;
                std::reverse(post.begin(), post.end());
                if (addBus("POST", post, true))
                    waves_.move(waves_.count() - 1, std::max(0, waves_.count() - 5));
                pinsChanged();
                start();
            }
        });
    });
}

void Session::openAdapter(const QString &id, const QString &serial, double frequency)
{
    const AdapterType *type = findAdapterType(id.toStdString());
    if (!type)
        return setStatus(tr("Unbekannter Adapter: %1").arg(id));
    const std::string s = serial.toStdString();
    connectChain(id, serial, frequency, QString::fromStdString(type->name), [type, s, frequency](Worker &) {
        return properprobe::openAdapter(type->id, s, frequency);
    });
}

void Session::openDemo()
{
    connectChain("demo", {}, 0, tr("Demo-Board (Simulation)"), [](Worker &w) {
        auto board = std::make_unique<DemoBoard>();
        DemoBoard *b = board.get();
        // open() clears the clock, so it is set in a task of its own.
        w.post([&w, b] {
            if (w.chain())
                w.setDemoClock([b](double t) { b->setTime(t); });
        });
        return board;
    });
}

std::vector<Device> Session::chips() const
{
    std::vector<Device> out;
    for (const DeviceInfo &d : devices_)
        out.push_back({d.idcode, d.irLength, d.bsdl});
    return out;
}

static int visibleCell(const PinMap &m) { return m.inputCell >= 0 ? m.inputCell : m.outputCell; }

QVariantList Session::jtagLive()
{
    std::vector<traffic::Pin> pins;
    for (const PinEntry &p : model_.pins)
        pins.push_back({p.device, visibleCell(p.map), p.label()});
    return traffic::scans(worker_.trace(), chips(), pins);
}

void Session::watchLine(int i)
{
    const bool valid = i >= 0 && i < int(model_.pins.size());
    worker_.watchLine(valid ? size_t(pin(i).device) : 0, valid ? visibleCell(pin(i).map) : -1, frequency_);
}

QString Session::pinLabel(int i) const { return i >= 0 && i < int(model_.pins.size()) ? pin(i).label() : QString(); }

QString Session::pinFunction(int i) const
{
    if (i < 0 || i >= int(model_.pins.size()) || !devices_[size_t(pin(i).device)].bsdl)
        return {};
    return QString::fromStdString(properprobe::pinFunction(devices_[size_t(pin(i).device)].bsdl->entity, pin(i).map.port));
}

Survey::Pin Session::cellOf(const PinEntry &p) { return {size_t(p.device), visibleCell(p.map)}; }

QStringList Session::pinLabels() const
{
    QStringList l;
    for (const PinEntry &p : model_.pins)
        l << p.label();
    return l;
}

QVariantMap Session::suggestI2c() const
{
    int scl = -1, sda = -1;
    for (int i = 0; i < int(model_.pins.size()); ++i) {
        const QString f = pinFunction(i);
        if (scl < 0 && f.startsWith("I2C1_SCL"))
            scl = i;
        if (sda < 0 && f.startsWith("I2C1_SDA"))
            sda = i;
    }
    for (int i = 0; i < int(model_.pins.size()); ++i) { // better: recognised
        if (pin(i).finding.kind == Survey::Finding::I2cClock)
            scl = i;
        if (pin(i).finding.kind == Survey::Finding::I2cData)
            sda = i;
    }
    return {{"scl", scl}, {"sda", sda}};
}

int Session::findPin(const QString &label) const
{
    for (int i = 0; i < int(model_.pins.size()); ++i)
        if (pin(i).label() == label || QString::fromStdString(pin(i).map.port) == label)
            return i;
    return -1;
}

void Session::closeAdapter()
{
    busLog_.cancel();
    watchLine(-1);
    worker_.setRunning(false);
    worker_.post([this] { worker_.close(); });
    worker_.restartTime();
    timer_.stop();
    running_ = false;
    setTriggerState("off");
    rate_ = 0;
    state_ = "idle";
    adapterId_.clear();
    adapterName_.clear();
    projectName_.clear();
    setDevices({});
    setStatus(tr("Nicht verbunden"));
    emit stateChanged();
    emit projectChanged();
    emit ticked();
}

void Session::setDevices(std::vector<DeviceInfo> d)
{
    devices_ = std::move(d);
    std::vector<std::shared_ptr<const Bsdl>> files;
    for (const auto &i : devices_)
        files.push_back(i.bsdl);
    worker_.post([=, this] {
        Chain *c = worker_.chain();
        if (!c || c->devices().size() != files.size())
            return;
        std::vector<int> lengths;
        for (size_t i = 0; i < files.size(); ++i)
            c->assign(i, files[i]);
        for (const Device &dev : c->devices())
            lengths.push_back(dev.irLength);
        worker_.forgetLast();
        QMetaObject::invokeMethod(this, [=, this] {
            if (lengths.size() != devices_.size())
                return;
            for (size_t i = 0; i < lengths.size(); ++i)
                devices_[i].irLength = lengths[i];
            emit devicesChanged();
        });
    });
    rebuildPins();
    emit devicesChanged();
}

void Session::setSurveying(bool on)
{
    settings_.setValue("surveying", on);
    worker_.setSurveying(on && triggerState_ != "armed" && triggerState_ != "fired");
    emit surveyingChanged();
}

void Session::rebuildPins()
{
    queries_.reset();
    busLog_.reset();
    // Keep names, watch list and waves of pins that still exist.
    std::map<QString, PinEntry> old;
    for (const PinEntry &p : model_.pins)
        old[p.key()] = p;
    std::vector<QJsonObject> oldWaves;
    for (const WaveRow &w : waves_.rows)
        oldWaves.push_back(rowToJson(w));

    waves_.setRows({});
    capture_.removeTracks();
    worker_.restartTime();
    std::vector<PinEntry> pins;
    for (size_t d = 0; d < devices_.size(); ++d) {
        if (!devices_[d].bsdl)
            continue;
        const std::string scope = "dev" + std::to_string(d);
        for (PinMap &m : buildPinMap(*devices_[d].bsdl, devices_[d].package.toStdString())) {
            if (!m.observable())
                continue;
            PinEntry p;
            p.device = int(d);
            p.map = std::move(m);
            if (const auto it = old.find(p.key()); it != old.end()) {
                p.alias = it->second.alias;
                p.watched = it->second.watched;
                p.inTrigger = it->second.inTrigger;
                p.outTrigger = it->second.outTrigger;
            }
            const std::string name = p.label().toStdString();
            if (p.map.inputCell >= 0)
                p.inTrack = capture_.addTrack(scope, name + "_i");
            if (p.map.outputCell >= 0)
                p.outTrack = capture_.addTrack(scope, name + "_o");
            pins.push_back(std::move(p));
        }
    }
    model_.reset(std::move(pins));
    std::vector<Survey::Pin> cells;
    for (const PinEntry &p : model_.pins)
        cells.push_back(cellOf(p));
    worker_.setSurveyPins(std::move(cells), frequency_);
    levels_.assign(capture_.tracks().size(), Level::Gap);
    setTriggerState("off");
    std::vector<WaveRow> rows;
    for (const QJsonObject &o : oldWaves)
        if (auto w = rowFromJson(o))
            rows.push_back(std::move(*w));
    waves_.setRows(std::move(rows));
    emit triggerChanged(); // conditions may be gone
    setValueTime(-1);
    emit recordingCleared();
    emit ticked();
}

void Session::start()
{
    if (state_ == "idle" || busy_ || running_)
        return;
    if (model_.pins.empty())
        return setStatus(tr("Zuerst einem Chip eine BSDL-Datei zuordnen"));
    if (capture_.full())
        return setStatus(tr("Speicher voll, bitte Aufzeichnung löschen"));
    setTriggerState("off");
    for (PinEntry &p : model_.pins)
        p.known = false; // record every value again after the pause
    running_ = true;
    rateSamples_ = 0;
    rateTimer_.start();
    worker_.setRunning(true);
    setStatus(tr("Aufzeichnung läuft"));
    updateState(true);
}

void Session::stop()
{
    if (!running_ || stopping_)
        return;
    stopping_ = true;
    worker_.setRunning(false);
    tick();
    stopping_ = false;
    running_ = false;
    if (triggerState_ != "done")
        setTriggerState("off", triggerTime_);
    rate_ = 0;
    setStatus(tr("Angehalten"));
    updateState(true);
    emit ticked();
}

void Session::updateState(bool live)
{
    if (state_ == "idle")
        return;
    state_ = !running_ ? "ready" : live ? "running" : "lost";
    emit stateChanged();
}

std::vector<TriggerCondition> Session::triggerConditions() const
{
    std::vector<TriggerCondition> c;
    for (const PinEntry &p : model_.pins) {
        if (p.inTrack >= 0 && p.inTrigger != TriggerKind::None)
            c.push_back({p.inTrack, p.inTrigger});
        if (p.outTrack >= 0 && p.outTrigger != TriggerKind::None)
            c.push_back({p.outTrack, p.outTrigger});
    }
    for (int r = 0; r < waves_.count(); ++r) {
        const WaveRow &w = waves_.rows[size_t(r)];
        if (w.match.isEmpty())
            continue;
        const auto p = parseBusPattern(w.match.toStdString(), int(w.pins.size()));
        const std::vector<int> tracks = waves_.tracks(r);
        for (size_t i = 0; p && i < tracks.size(); ++i)
            if (p->kinds[i] != TriggerKind::None)
                c.push_back({tracks[i], p->kinds[i]});
    }
    return c;
}

void Session::setTriggerState(const QString &s, double time)
{
    if (s == triggerState_ && time == triggerTime_)
        return;
    triggerState_ = s;
    triggerTime_ = time;
    setSurveying(surveying()); // no gaps around a trigger
    emit triggerChanged();
}

void Session::setTriggerBefore(double s)
{
    triggerBefore_ = std::clamp(s, 0.0, 3600.0);
    emit triggerChanged();
}

void Session::setTriggerAfter(double s)
{
    triggerAfter_ = std::clamp(s, 0.0, 3600.0);
    emit triggerChanged();
}

void Session::armTrigger()
{
    if (state_ == "idle" || busy_)
        return;
    if (!triggerUsable())
        return setStatus(tr("Zuerst bei einer Kurve eine Triggerbedingung wählen"));
    stop();
    clear();
    start();
    if (!running_)
        return;
    trigger_.arm(triggerConditions());
    setTriggerState("armed");
    setStatus(tr("Warte auf Trigger"));
}

void Session::clear()
{
    capture_.clear();
    levels_.assign(levels_.size(), Level::Gap);
    if (triggerState_ == "armed")
        trigger_.gap();
    else
        setTriggerState("off");
    worker_.restartTime();
    for (PinEntry &p : model_.pins)
        p.known = false;
    setValueTime(-1);
    model_.touchAll();
    emit recordingCleared();
    emit ticked();
}

void Session::tick()
{
    Worker::Update u = worker_.take();
    std::vector<bool> changed(model_.pins.size(), false);
    for (const Worker::Frame &f : u.frames) {
        if (f.gap) {
            capture_.gap(f.time);
            levels_.assign(levels_.size(), Level::Gap);
            trigger_.gap();
            if (stopping_ && &f == &u.frames.back())
                continue; // only paused: keep showing the last values
            for (size_t i = 0; i < changed.size(); ++i) {
                model_.pins[i].known = false;
                changed[i] = true;
            }
            continue;
        }
        if (f.boundary.size() != devices_.size())
            continue; // taken before the devices changed
        for (size_t i = 0; i < model_.pins.size(); ++i) {
            PinEntry &p = model_.pins[i];
            const auto &bsdl = devices_[size_t(p.device)].bsdl;
            const Bits &bits = f.boundary[size_t(p.device)];
            if (!bsdl || bits.size() != bsdl->cells.size())
                continue;
            const PinState s = decodePin(*bsdl, p.map, bits);
            if (p.known && s == p.state)
                continue;
            p.state = s;
            p.known = true;
            changed[i] = true;
            const auto set = [&](int track, Level l) {
                capture_.set(track, f.time, l);
                levels_[size_t(track)] = l;
            };
            if (p.inTrack >= 0)
                set(p.inTrack, *s.input ? Level::High : Level::Low);
            if (p.outTrack >= 0)
                set(p.outTrack, toLevel(s.output));
        }
        if (triggerState_ == "armed" && trigger_.feed(levels_)) {
            setTriggerState("fired", f.time);
            setStatus(tr("Trigger ausgelöst bei %1 s").arg(f.time, 0, 'f', 4));
        }
    }
    if (u.findings.size() == model_.pins.size())
        for (size_t i = 0; i < changed.size(); ++i)
            if (!(model_.pins[i].finding == u.findings[i])) {
                model_.pins[i].finding = u.findings[i];
                changed[i] = true;
            }
    for (size_t i = 0; i < changed.size(); ++i)
        if (changed[i])
            model_.touch(int(i));
    if (!running_)
        return;
    if (u.time >= 0)
        capture_.extend(u.time);
    if (triggerState_ == "armed")
        capture_.trim(capture_.end() - triggerBefore_);
    else if (triggerState_ == "fired")
        capture_.trim(triggerTime_ - triggerBefore_);

    rateSamples_ += u.samples;
    if (rateTimer_.elapsed() >= 500) {
        rate_ = double(rateSamples_) * 1000.0 / double(rateTimer_.restart());
        rateSamples_ = 0;
    }
    if (u.time >= 0 && (state_ == "running") != u.live) {
        updateState(u.live);
        if (u.live)
            setStatus(triggerState_ == "armed" ? tr("Warte auf Trigger") : tr("Aufzeichnung läuft"));
    }
    if (!u.message.empty())
        setStatus(readable(u.message));
    if (u.failed) {
        running_ = false;
        rate_ = 0;
        setTriggerState("off", triggerTime_);
        updateState(false);
    } else if (triggerState_ == "fired" && !stopping_ && capture_.end() >= triggerTime_ + triggerAfter_) {
        const double t = triggerTime_;
        setTriggerState("done", t);
        stop();
        setStatus(tr("Trigger bei %1 s, Aufzeichnung fertig").arg(t, 0, 'f', 4));
        emit triggerDone(capture_.begin(), capture_.end());
        return;
    } else if (capture_.full()) {
        stop();
        setStatus(tr("Speicher voll, Aufzeichnung angehalten"));
    }
    if (waves_.valueTime < 0 && ++ticks_ % 3 == 0)
        waves_.touchAll();
    emit ticked();
}

void Session::setValueTime(double t)
{
    if (t == waves_.valueTime)
        return;
    waves_.valueTime = t;
    waves_.touchAll();
    emit valueTimeChanged();
}

void Session::assignBsdl(int device, const QUrl &file)
{
    if (device < 0 || device >= int(devices_.size()))
        return;
    if (!demo() && running_) // another file discards the recording
        return setStatus(tr("Zum Wechseln der BSDL-Datei zuerst anhalten"));
    const QString path = file.toLocalFile();
    try {
        auto b = std::make_shared<Bsdl>(loadBsdl(QFile::encodeName(path).toStdString()));
        const auto &idcode = devices_[size_t(device)].idcode;
        if (!demo() && idcode && !b->isForChip(*idcode))
            return setStatus(tr("%1 gehört nicht zu Chip %2, die IDCODE ist eine andere").arg(QFileInfo(path).fileName()).arg(device));
        auto d = devices_;
        d[size_t(device)].bsdl = b;
        d[size_t(device)].file = path;
        d[size_t(device)].package.clear();
        d[size_t(device)].shape = 0;
        if (!demo())
            return checkBsdl(device, std::move(d));
        stop();
        setDevices(std::move(d));
        setStatus(b->warnings.empty() ? tr("%1 zugeordnet").arg(QString::fromStdString(b->entity))
                                      : tr("Hinweis zur BSDL-Datei: %1").arg(QString::fromStdString(b->warnings[0])));
    } catch (const BsdlError &e) {
        setStatus(tr("BSDL-Datei nicht lesbar: %1").arg(QString::fromStdString(e.what())));
    }
}

// Measures the boundary register and takes over the files only if they fit.
void Session::checkBsdl(int device, std::vector<DeviceInfo> d)
{
    if (busy_ || state_ == "idle")
        return;
    std::vector<BsdlList> lists;
    std::vector<std::shared_ptr<const Bsdl>> before;
    for (size_t i = 0; i < d.size(); ++i) {
        lists.push_back(d[i].bsdl ? BsdlList{d[i].bsdl} : BsdlList{});
        before.push_back(devices_[i].bsdl);
    }
    busy_ = true;
    setStatus(tr("Prüfe BSDL-Datei …"));
    emit stateChanged();
    worker_.post([=, this] {
        QString error;
        try {
            Chain *c = worker_.chain();
            if (!c || c->devices().size() != lists.size())
                throw ChainError("chain changed");
            const BsdlMatch m = matchBsdl(*c, lists)[size_t(device)];
            // Without all instruction lengths nothing can be measured yet.
            const bool complete = std::all_of(c->devices().begin(), c->devices().end(),
                                              [](const Device &x) { return x.irLength > 0; });
            if (m.status == MatchStatus::Wrong)
                error = tr("Chip %1: BSDL-Datei passt nicht, der Chip hat eine andere Zellenzahl").arg(device);
            else if (!m.measured && complete)
                error = tr("Chip %1: BSDL-Datei passt nicht zur Kette").arg(device);
            if (!error.isEmpty()) // go on with the old files
                for (size_t i = 0; i < before.size(); ++i)
                    c->assign(i, before[i]);
        } catch (const std::exception &e) {
            error = readable(e.what());
        }
        QMetaObject::invokeMethod(this, [=, this] {
            busy_ = false;
            emit stateChanged();
            if (state_ == "idle")
                return; // disconnected meanwhile
            if (!error.isEmpty())
                return setStatus(error);
            const Bsdl &b = *d[size_t(device)].bsdl;
            setDevices(d);
            setStatus(b.warnings.empty() ? tr("%1 zugeordnet").arg(QString::fromStdString(b.entity))
                                         : tr("Hinweis zur BSDL-Datei: %1").arg(QString::fromStdString(b.warnings[0])));
        });
    });
}

void Session::setPackage(int device, const QString &package)
{
    if (device < 0 || device >= int(devices_.size()))
        return;
    DeviceInfo &d = devices_[size_t(device)];
    const std::string name = package.toStdString();
    if (!d.bsdl || !d.bsdl->packages.count(name) || choosePackage(*d.bsdl, d.package.toStdString()) == name)
        return;
    d.package = package;
    d.shape = 0;
    std::map<std::string, std::vector<std::string>> pins;
    for (PinMap &m : buildPinMap(*d.bsdl, name))
        pins[m.port] = std::move(m.pins);
    bool named = false;
    for (PinEntry &p : model_.pins)
        if (p.device == device) {
            p.map.pins = pins[p.map.port];
            named = named || !p.alias.isEmpty();
        }
    model_.touchAll();
    waves_.setRows(waves_.rows); // labels
    emit devicesChanged();
    setStatus(named ? tr("Gehäuse %1. Importierte Namen gehören noch zum alten Gehäuse, bitte neu einlesen").arg(package)
                    : tr("Gehäuse %1").arg(package));
}

void Session::setShape(int device, int shape)
{
    if (device < 0 || device >= int(devices_.size()) || shape < 0 || shape > int(PackageShape::Dual))
        return;
    devices_[size_t(device)].shape = shape;
    emit devicesChanged();
}

Level Session::level(int i, bool output) const
{
    const PinEntry &p = pin(i);
    const int track = output ? p.outTrack : p.inTrack;
    if (track < 0)
        return Level::Gap;
    return waves_.valueTime < 0 ? p.level(output) : capture_.at(track, waves_.valueTime);
}

std::vector<PackagePin> Session::packagePins(int device) const
{
    std::vector<PackagePin> out;
    if (device < 0 || device >= int(devices_.size()) || !devices_[size_t(device)].bsdl)
        return out;
    const DeviceInfo &d = devices_[size_t(device)];
    std::map<std::string, int> entries;
    for (size_t i = 0; i < model_.pins.size(); ++i)
        if (model_.pins[i].device == device)
            entries[model_.pins[i].map.port] = int(i);
    for (const PinMap &m : buildPinMap(*d.bsdl, d.package.toStdString())) {
        const auto it = entries.find(m.port);
        for (const std::string &pin : m.pins)
            out.push_back({QString::fromStdString(pin), QString::fromStdString(m.port), it == entries.end() ? -1 : it->second});
    }
    return out;
}

void Session::importNames(int device, const QUrl &file)
{
    if (device < 0 || device >= int(devices_.size()) || !devices_[size_t(device)].bsdl)
        return setStatus(tr("Zuerst dem Chip eine BSDL-Datei zuordnen"));
    static const std::map<QString, PinFileType> types{
        {"qsf", PinFileType::Qsf}, {"ucf", PinFileType::Ucf}, {"xdc", PinFileType::Xdc}};
    const auto type = types.find(QFileInfo(file.toLocalFile()).suffix().toLower());
    if (type == types.end())
        return setStatus(tr("Namen können nur aus .qsf, .ucf und .xdc gelesen werden"));
    QFile f(file.toLocalFile());
    if (!f.open(QIODevice::ReadOnly))
        return setStatus(tr("Datei nicht lesbar: %1").arg(f.errorString()));
    std::map<std::string, QString> names; // by pin
    for (const PinName &n : parsePinNames(f.readAll().toStdString(), type->second))
        names[normalPin(n.pin)] = QString::fromStdString(n.signal);
    if (names.empty())
        return setStatus(tr("In der Datei stehen keine Pin-Zuordnungen"));
    const DeviceInfo &info = devices_[size_t(device)];
    const std::string package = choosePackage(*info.bsdl, info.package.toStdString());
    std::string best = package;
    std::map<std::string, size_t> hits;
    for (const auto &[name, ports] : info.bsdl->packages) {
        for (const auto &[port, pins] : ports)
            for (const std::string &pin : pins)
                hits[name] += names.count(normalPin(pin));
        if (hits[name] > hits[best])
            best = name;
    }
    if (best != package) // names on wrong pins would be worse than none
        return setStatus(tr("Die Datei passt besser zum Gehäuse %1 (%2 statt %3 Pins). Bitte zuerst das Gehäuse umstellen")
                             .arg(QString::fromStdString(best)).arg(hits[best]).arg(hits[package]));
    size_t found = 0;
    for (PinEntry &p : model_.pins)
        if (p.device == device)
            for (const std::string &pin : p.map.pins)
                if (const auto it = names.find(normalPin(pin)); it != names.end()) {
                    p.alias = it->second;
                    ++found;
                    break;
                }
    if (!found)
        return setStatus(tr("Kein Pin aus der Datei passt zu diesem Chip. Anderes Gehäuse?"));
    pinsChanged();
    waves_.setRows(waves_.rows); // labels
    setStatus(found == names.size() ? tr("%1 Namen übernommen").arg(found)
                                    : tr("%1 von %2 Namen übernommen, die anderen Pins sind nicht beobachtbar oder fehlen")
                                          .arg(found).arg(names.size()));
}

void Session::setBsdlFolder(const QUrl &folder)
{
    settings_.setValue("bsdlFolder", folder.toLocalFile());
    emit bsdlFolderChanged();
}

void Session::toggleWave(int pin)
{
    if (pin < 0 || pin >= int(model_.pins.size()))
        return;
    if (waves_.hasPin(pin))
        waves_.removePin(pin);
    else
        waves_.addPin(pin);
    model_.touch(pin);
}

void Session::addWaves(const QList<int> &pins)
{
    for (int p : pins)
        if (p >= 0 && p < int(model_.pins.size()))
            waves_.addPin(p);
    model_.touchAll();
}

void Session::clearWaves()
{
    waves_.clearTriggers();
    waves_.setRows({});
    model_.touchAll();
}

QStringList Session::labels(const QList<int> &pins) const
{
    QStringList l;
    for (int p : pins)
        l << (p >= 0 && p < int(model_.pins.size()) ? model_.pins[size_t(p)].label() : QString("?"));
    return l;
}

QVariantMap Session::suggestBus(const QList<int> &pins) const
{
    std::vector<std::string> names;
    for (const QString &n : labels(pins))
        names.push_back(n.toStdString());
    QVariantList order;
    for (int i : busOrder(names))
        order << pins[i];
    const bool output = std::any_of(pins.begin(), pins.end(), [&](int p) {
        return p >= 0 && p < int(model_.pins.size()) && model_.pins[size_t(p)].inTrack < 0;
    });
    return {{"name", QString::fromStdString(busName(names))}, {"pins", order}, {"output", output}};
}

bool Session::addBus(const QString &name, const QList<int> &pins, bool output)
{
    if (pins.size() < 2 || pins.size() > qsizetype(MaxBusWidth)) {
        setStatus(tr("Ein Bus braucht 2 bis %1 Pins").arg(MaxBusWidth));
        return false;
    }
    for (int p : pins)
        if (p < 0 || p >= int(model_.pins.size()))
            return false;
    waves_.addBus({-1, output, name.trimmed().isEmpty() ? tr("Bus") : name.trimmed(), {pins.begin(), pins.end()}});
    return true;
}

void Session::pinsChanged()
{
    for (const PinEntry &p : model_.pins) { // for the VCD export
        const std::string name = p.label().toStdString();
        if (p.inTrack >= 0)
            capture_.renameTrack(p.inTrack, name + "_i");
        if (p.outTrack >= 0)
            capture_.renameTrack(p.outTrack, name + "_o");
    }
    model_.touchAll();
    waves_.touchAll();
}

void Session::toggleWatch(int pin)
{
    if (pin < 0 || pin >= int(model_.pins.size()))
        return;
    model_.pins[size_t(pin)].watched = !model_.pins[size_t(pin)].watched;
    model_.touch(pin);
}

void Session::rename(int pin, const QString &name)
{
    if (pin < 0 || pin >= int(model_.pins.size()))
        return;
    model_.pins[size_t(pin)].alias = name.trimmed();
    pinsChanged();
    waves_.setRows(waves_.rows); // labels
}

QJsonObject Session::rowToJson(const WaveRow &w) const
{
    if (w.isBus()) {
        QJsonArray pins;
        for (int p : w.pins)
            pins << model_.pins[size_t(p)].key();
        return {{"bus", w.name}, {"pins", pins}, {"output", w.output}, {"match", w.match}};
    }
    const PinEntry &p = model_.pins[size_t(w.pin)];
    return {{"pin", p.key()}, {"output", w.output}, {"trigger", int(w.output ? p.outTrigger : p.inTrigger)}};
}

std::optional<WaveRow> Session::rowFromJson(const QJsonObject &o) const
{
    const auto find = [&](const QString &key) {
        const auto it = std::find_if(model_.pins.begin(), model_.pins.end(), [&](const PinEntry &p) { return p.key() == key; });
        return it == model_.pins.end() ? -1 : int(it - model_.pins.begin());
    };
    WaveRow w;
    w.output = o["output"].toBool();
    if (o.contains("bus")) {
        w.name = o["bus"].toString();
        for (const QJsonValue &v : o["pins"].toArray())
            w.pins.push_back(find(v.toString()));
        // With a bit missing the number would be wrong.
        if (w.pins.size() < 2 || w.pins.size() > MaxBusWidth || std::find(w.pins.begin(), w.pins.end(), -1) != w.pins.end())
            return {};
        if (const auto p = parseBusPattern(o["match"].toString().toStdString(), int(w.pins.size())))
            w.match = QString::fromStdString(p->text);
        return w;
    }
    w.pin = find(o["pin"].toString());
    if (w.pin < 0)
        return {};
    const PinEntry &p = model_.pins[size_t(w.pin)];
    if ((w.output ? p.outTrack : p.inTrack) < 0)
        return {};
    return w;
}

void Session::saveProject(const QUrl &file)
{
    const QString path = file.toLocalFile();
    const QDir dir = QFileInfo(path).absoluteDir();
    QJsonArray devices, waves;
    for (const DeviceInfo &d : devices_) {
        QJsonObject o;
        if (d.idcode)
            o["idcode"] = hex(*d.idcode);
        if (!d.file.isEmpty())
            o["bsdl"] = dir.relativeFilePath(d.file);
        if (!d.package.isEmpty())
            o["package"] = d.package;
        if (d.shape)
            o["shape"] = d.shape;
        devices << o;
    }
    QJsonObject names;
    QJsonArray watch;
    for (const PinEntry &p : model_.pins) {
        if (!p.alias.isEmpty())
            names[p.key()] = p.alias;
        if (p.watched)
            watch << p.key();
    }
    for (const WaveRow &w : waves_.rows)
        waves << rowToJson(w);
    const QJsonObject o{{"version", 1},       {"adapter", adapterId_}, {"serial", serial_}, {"frequency", frequency_},
                        {"devices", devices}, {"names", names},        {"watch", watch},    {"waves", waves},
                        {"triggerBefore", triggerBefore_}, {"triggerAfter", triggerAfter_}};
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson()) < 0 || !f.commit())
        return setStatus(tr("Projekt nicht gespeichert: %1").arg(f.errorString()));
    projectName_ = QFileInfo(path).completeBaseName();
    emit projectChanged();
    setStatus(capture_.empty() ? tr("Projekt gespeichert")
                               : tr("Projekt gespeichert, Aufnahme nicht enthalten"));
}

void Session::loadProject(const QUrl &file)
{
    if (busy_)
        return;
    QFile f(file.toLocalFile());
    if (!f.open(QIODevice::ReadOnly))
        return setStatus(tr("Projekt nicht lesbar: %1").arg(f.errorString()));
    QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o["version"].toInt() != 1)
        return setStatus(tr("Das ist keine passende Projektdatei"));
    o["path"] = QFileInfo(f.fileName()).absoluteFilePath();
    const QString id = o["adapter"].toString();
    pending_ = o;
    if (id == "demo")
        openDemo();
    else
        openAdapter(id, o["serial"].toString(), o["frequency"].toDouble(1e6));
    if (!busy_)
        pending_ = {};
}

void Session::applyProject()
{
    const QJsonObject o = std::exchange(pending_, {});
    const QFileInfo info(o["path"].toString());
    const QJsonArray saved = o["devices"].toArray();
    QString problem;
    if (saved.size() != qsizetype(devices_.size()))
        problem = tr("Die Kette hat jetzt %1 statt %2 Chips").arg(devices_.size()).arg(saved.size());
    auto d = devices_;
    for (size_t i = 0; i < d.size() && qsizetype(i) < saved.size(); ++i) {
        const QJsonObject s = saved[qsizetype(i)].toObject();
        if (s["idcode"].toString() != (d[i].idcode ? hex(*d[i].idcode) : QString())) {
            problem = tr("Chip %1 ist ein anderer als im Projekt").arg(i);
            continue;
        }
        d[i].package = s["package"].toString();
        d[i].shape = std::clamp(s["shape"].toInt(), 0, int(PackageShape::Dual));
        if (!s.contains("bsdl"))
            continue;
        const QString path = info.absoluteDir().absoluteFilePath(s["bsdl"].toString());
        try {
            d[i].bsdl = std::make_shared<Bsdl>(loadBsdl(QFile::encodeName(path).toStdString()));
            d[i].file = path;
        } catch (const BsdlError &e) {
            problem = QString::fromStdString(e.what());
        }
    }
    for (DeviceInfo &i : d)
        if (i.bsdl && !i.package.isEmpty() && !i.bsdl->packages.count(i.package.toStdString())) {
            problem = tr("Gehäuse %1 steht nicht in der BSDL-Datei").arg(i.package);
            i.package.clear();
        }
    setDevices(std::move(d));
    const QJsonObject names = o["names"].toObject();
    const QJsonArray watch = o["watch"].toArray();
    for (size_t i = 0; i < model_.pins.size(); ++i) {
        PinEntry &p = model_.pins[i];
        p.alias = names[p.key()].toString();
        p.watched = watch.contains(p.key());
    }
    std::vector<WaveRow> rows;
    std::vector<int> triggers;
    for (const QJsonValue &v : o["waves"].toArray()) {
        const QJsonObject j = v.toObject();
        if (auto w = rowFromJson(j)) {
            rows.push_back(std::move(*w));
            triggers.push_back(j["trigger"].toInt());
        } else if (j.contains("bus")) {
            problem = tr("Bus %1 passt nicht zu den Chips").arg(j["bus"].toString());
        }
    }
    waves_.setRows(std::move(rows));
    for (size_t r = 0; r < triggers.size(); ++r)
        waves_.setTrigger(int(r), triggers[r]);
    setTriggerBefore(o["triggerBefore"].toDouble(1));
    setTriggerAfter(o["triggerAfter"].toDouble(2));
    pinsChanged();
    projectName_ = info.completeBaseName();
    emit projectChanged();
    setStatus(problem.isEmpty() ? tr("Projekt geladen") : problem);
}

void Session::exportVcd(const QUrl &file)
{
    if (capture_.empty())
        return setStatus(tr("Noch nichts aufgezeichnet"));
    std::ostringstream s;
    capture_.writeVcd(s);
    const std::string data = s.str();
    QSaveFile f(file.toLocalFile());
    if (!f.open(QIODevice::WriteOnly) || f.write(data.data(), qint64(data.size())) < 0 || !f.commit())
        return setStatus(tr("VCD nicht gespeichert: %1").arg(f.errorString()));
    setStatus(tr("VCD gespeichert: %1").arg(QFileInfo(f.fileName()).fileName()));
}
