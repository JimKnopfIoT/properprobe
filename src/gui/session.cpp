// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "session.h"

#include "adapters.h"
#include "compat.h"
#include "demoboard.h"
#include "husky.h"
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
#include <QStandardPaths>

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

using namespace properprobe;

namespace {

QString hex(uint32_t v) { return "0x" + QString::number(v, 16).rightJustified(8, '0').toUpper(); }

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
        {"no FPGA file for the Husky", QT_TRANSLATE_NOOP("Session", "Für den Husky fehlt die Datei bitstream.bit aus der ChipWhisperer-Software 7, Ordner hardware/firmware/cwhusky. Bitte nach Dokumente oder Downloads kopieren.")},
        {"the Husky did not come back", QT_TRANSLATE_NOOP("Session", "Der Husky hat sich im JTAG-Modus nicht zurückgemeldet, bitte neu anstecken")},
        {"the FPGA of the Husky", QT_TRANSLATE_NOOP("Session", "Das FPGA im Husky startet nicht richtig, bitte neu anstecken")},
        {"target has no supply", QT_TRANSLATE_NOOP("Session", "Das Board hat keine Spannung (VTref am J-Link)")},
        {"no such J-Link", QT_TRANSLATE_NOOP("Session", "Dieser J-Link ist nicht angeschlossen")},
        {"chain changed", QT_TRANSLATE_NOOP("Session", "Die Kette hat sich geändert")},
        {"pins are driven", QT_TRANSLATE_NOOP("Session", "Ein Chip treibt seine Pins (EXTEST), zuerst wieder auf Beobachten stellen")},
        {"the chip does not answer", QT_TRANSLATE_NOOP("Session", "Der Chip antwortet nicht")},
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

// All files in the folders whose IDCODE fits, sorted by name.
BsdlFiles findBsdl(const QStringList &folders, uint32_t idcode)
{
    std::map<QString, std::shared_ptr<const Bsdl>> found;
    for (const QString &folder : folders) {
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
    model_.drivable = [this](int pin) {
        if (!drivable(pin))
            return 0;
        const PinEntry &p = this->pin(pin);
        return devices_[size_t(p.device)].bsdl->cells[size_t(p.map.outputCell)].controlCell ? 2 : 1;
    };
    model_.use = [this](int pin) {
        const PinUseText u = pinUse(pin);
        return u.source >= PinUseText::Seen ? u.text : QString();
    };
    connect(&roles_, &PinRoles::changed, this, [this] {
        model_.touchAll();
        waves_.touchAll();
    });
    connect(&waves_, &WaveModel::triggersChanged, this, &Session::triggerChanged);
    timer_.setInterval(33);
    connect(&timer_, &QTimer::timeout, this, &Session::tick);
    reconnectTimer_.setInterval(1000);
    connect(&reconnectTimer_, &QTimer::timeout, this, &Session::reconnect);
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
                         {"maker", d.idcode ? QString(manufacturer(*d.idcode)) : QString()},
                         {"irLength", d.irLength},
                         {"debugPort", d.idcode && isArmDebugPort(*d.idcode)},
                         {"instruction", !d.bsdl || d.mode == Mode::Bypass ? "BYPASS" : d.mode == Mode::Extest ? "EXTEST" : "SAMPLE"},
                         {"canExtest", d.bsdl && !d.bsdl->opcode("EXTEST").empty() && !d.bsdl->sampleOpcode().empty()},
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
    opener_ = open;
    setStatus(id == "husky" ? tr("Bereite den Husky vor, das dauert einige Sekunden …") : tr("Suche Kette …"));
    emit stateChanged();
    QStringList folders = searchFolders_;
    if (!bsdlFolder().isEmpty())
        folders << bsdlFolder();
    std::vector<std::string> husky;
    for (const QString &f : folders + QStringList{QStandardPaths::writableLocation(QStandardPaths::AppDataLocation),
                                                  QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                                                  QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)})
        if (!f.isEmpty())
            husky.push_back(QFile::encodeName(f).toStdString());
    setHuskyFolders(std::move(husky));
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
                const BsdlFiles f = d.idcode ? findBsdl(folders, *d.idcode) : BsdlFiles{};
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
        runIn(this, [=, this] {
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
        out.push_back({d.idcode, d.irLength, d.bsdl, d.mode, d.drive});
    return out;
}

static int visibleCell(const PinMap &m) { return m.inputCell >= 0 ? m.inputCell : m.outputCell; }

QVariantList Session::jtagLive()
{
    std::vector<traffic::Pin> pins;
    for (const PinEntry &p : model_.pins)
        if (!p.fixed())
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

Session::PinUseText Session::pinUse(int i) const
{
    if (i < 0 || i >= int(model_.pins.size()))
        return {};
    const PinEntry &p = pin(i);
    const QString seen = traffic::name(p.finding);
    if (const PinUse *u = roles_.at(p.device, p.map.port, waves_.valueTime)) {
        const bool used = u->kind != PinUse::NoClock && u->kind != PinUse::Reset && u->kind != PinUse::Off && u->kind != PinUse::Idle;
        return {PinRoles::text(*u) + (seen.isEmpty() ? "" : "  ·  " + seen), PinUseText::Read, used || !seen.isEmpty()};
    }
    if (!seen.isEmpty())
        return {seen, PinUseText::Seen};
    const QString possible = pinFunction(i);
    return {possible, possible.isEmpty() ? PinUseText::Unknown : PinUseText::Possible};
}

QString Session::pinUseDetail(int i) const
{
    const PinEntry &p = pin(i);
    const PinUse *now = roles_.at(p.device, p.map.port, waves_.valueTime);
    if (!now)
        return {};
    const auto steps = roles_.history(p.device, p.map.port);
    if (steps.size() < 2)
        return PinRoles::detail(*now);
    QStringList l;
    const size_t from = steps.size() > 5 ? steps.size() - 4 : 1;
    l << PinRoles::text(steps[0].second);
    if (from > 1)
        l << "…";
    for (size_t k = from; k < steps.size(); ++k)
        l << tr("ab %1 s %2").arg(steps[k].first, 0, 'f', 2).arg(PinRoles::text(steps[k].second));
    return l.join(" → ");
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
    reconnectTimer_.stop();
    ++connection_;
    busLog_.cancel();
    watchLine(-1);
    worker_.setRunning(false);
    worker_.post([this] { worker_.close(); });
    danger_.disconnected();
    roles_.stop();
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
        runIn(this, [=, this] {
            if (lengths.size() != devices_.size())
                return;
            for (size_t i = 0; i < lengths.size(); ++i)
                devices_[i].irLength = lengths[i];
            emit devicesChanged();
            emit queries_.changed(); // the chip may be usable now
            emit danger_.changed();
            emit roles_.changed();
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
    roles_.cleared(); // the time starts again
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
    if (reconnectTimer_.isActive()) { // tick() may have started it
        reconnectTimer_.stop();
        ++connection_;
    }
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
    roles_.cleared();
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
            const DeviceInfo &dev = devices_[size_t(p.device)];
            const auto &bsdl = dev.bsdl;
            const Bits &bits = f.boundary[size_t(p.device)];
            const auto set = [&](int track, Level l) {
                capture_.set(track, f.time, l);
                levels_[size_t(track)] = l;
            };
            if (bsdl && bits.empty() && dev.mode == Mode::Bypass && p.known) { // left out: nothing known
                for (int track : {p.inTrack, p.outTrack})
                    if (track >= 0)
                        set(track, Level::Gap);
                p.known = false;
                changed[i] = true;
                continue;
            }
            if (!bsdl || bits.size() != bsdl->cells.size())
                continue;
            PinState s = decodePin(*bsdl, p.map, bits);
            if (dev.mode == Mode::Extest && dev.drive.size() == bits.size()) // what goes out, not what the core wants
                s.output = decodePin(*bsdl, p.map, dev.drive).output;
            if (p.known && s == p.state)
                continue;
            p.state = s;
            p.known = true;
            changed[i] = true;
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
    // A cursor placed ahead of the recording has values once it gets there.
    const bool ahead = waves_.valueTime >= capture_.end();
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
    if (u.failed && reconnecting_ && !stopping_) {
        rate_ = 0;
        lost();
    } else if (u.failed) {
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
    if (waves_.valueTime < 0 ? ++ticks_ % 3 == 0 : ahead) {
        waves_.touchAll();
        if (ahead)
            emit valueTimeChanged();
    }
    emit ticked();
}

// The adapter disappeared: the recording stays and goes on with the same clock
// as soon as the same chips answer again.
void Session::lost()
{
    danger_.disconnected();
    roles_.stop();
    if (triggerState_ != "done")
        setTriggerState("off", triggerTime_);
    for (DeviceInfo &d : devices_) // nothing drives the pins any more
        if (d.mode == Mode::Extest) {
            d.mode = Mode::Sample;
            d.drive.clear();
        }
    model_.touchAll();
    waves_.touchDrivable();
    state_ = "unplugged";
    emit devicesChanged();
    emit stateChanged();
    setStatus(tr("Adapter getrennt, warte auf ihn"));
    reconnectTimer_.start();
}

void Session::reconnect()
{
    if (reconnectBusy_)
        return;
    reconnectBusy_ = true;
    std::vector<std::shared_ptr<const Bsdl>> files;
    std::vector<std::optional<uint32_t>> ids;
    std::vector<bool> bypassed;
    for (const DeviceInfo &d : devices_) {
        files.push_back(d.bsdl);
        ids.push_back(d.idcode);
        bypassed.push_back(d.mode == Mode::Bypass && d.bsdl);
    }
    worker_.post([=, this, open = opener_, connection = connection_] {
        QString error;
        try {
            worker_.close(); // the old handle must go first
            worker_.open(open(worker_));
            Chain &chain = *worker_.chain();
            chain.detect();
            bool same = chain.devices().size() == ids.size();
            for (size_t i = 0; same && i < ids.size(); ++i)
                same = chain.devices()[i].idcode == ids[i];
            if (!same)
                throw ChainError("chain changed");
            for (size_t i = 0; i < files.size(); ++i) {
                chain.assign(i, files[i]);
                if (bypassed[i])
                    chain.setMode(i, Mode::Bypass);
            }
        } catch (const std::exception &e) {
            error = readable(e.what());
            worker_.close();
        }
        runIn(this, [=, this] {
            reconnectBusy_ = false;
            if (connection != connection_ || !running_ || state_ != "unplugged")
                return; // stopped or disconnected meanwhile
            if (!error.isEmpty())
                return setStatus(tr("Adapter getrennt, warte auf ihn") + "  ·  " + error);
            reconnectTimer_.stop();
            worker_.setRunning(true);
            updateState(true);
            setStatus(tr("Aufzeichnung läuft"));
        });
    });
}

void Session::setValueTime(double t)
{
    if (t == waves_.valueTime)
        return;
    waves_.valueTime = t;
    waves_.touchAll();
    if (roles_.changes())
        model_.touchAll();
    emit valueTimeChanged();
}

void Session::assignBsdl(int device, const QUrl &file)
{
    if (device < 0 || device >= int(devices_.size()))
        return;
    if (!demo() && running_) // another file discards the recording
        return setStatus(tr("Zum Wechseln der BSDL-Datei zuerst anhalten"));
    if (std::any_of(devices_.begin(), devices_.end(), [](const DeviceInfo &d) { return d.mode == Mode::Extest; }))
        return setStatus(tr("Ein Chip treibt seine Pins (EXTEST), zuerst wieder auf Beobachten stellen"));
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
        d[size_t(device)].mode = Mode::Sample;
        d[size_t(device)].drive.clear();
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
        runIn(this, [=, this] {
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
            out.push_back({QString::fromStdString(pin), QString::fromStdString(m.port),
                           it == entries.end() || !m.observable() ? -1 : it->second});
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
        if (p < 0 || p >= int(model_.pins.size()) || pin(p).fixed())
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
    if (pin < 0 || pin >= int(model_.pins.size()) || this->pin(pin).fixed())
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
        if (w.pins.size() < 2 || w.pins.size() > MaxBusWidth || std::find(w.pins.begin(), w.pins.end(), -1) != w.pins.end()
            || std::any_of(w.pins.begin(), w.pins.end(), [&](int p) { return model_.pins[size_t(p)].fixed(); }))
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

QJsonObject Session::projectJson(const QDir &dir) const
{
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
    return {{"version", 1},       {"adapter", adapterId_}, {"serial", serial_}, {"frequency", frequency_},
            {"devices", devices}, {"names", names},        {"watch", watch},    {"waves", waves},
            {"triggerBefore", triggerBefore_}, {"triggerAfter", triggerAfter_}};
}

void Session::saveProject(const QUrl &file)
{
    const QString path = file.toLocalFile();
    const QJsonObject o = projectJson(QFileInfo(path).absoluteDir());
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
    projectName_ = o.contains("name") ? o["name"].toString() : info.completeBaseName();
    emit projectChanged();
    setStatus(!problem.isEmpty() ? problem : o["rescan"].toBool() ? tr("Kette neu eingelesen") : tr("Projekt geladen"));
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

bool Session::drivable(int i) const
{
    if (i < 0 || i >= int(model_.pins.size()))
        return false;
    const PinEntry &p = pin(i);
    const DeviceInfo &d = devices_[size_t(p.device)];
    return d.mode == Mode::Extest && d.bsdl && p.map.outputCell >= 0 && d.drive.size() == d.bsdl->cells.size();
}

void Session::setInstruction(int device, const QString &name)
{
    if (device < 0 || device >= int(devices_.size()) || busy_ || state_ == "idle")
        return;
    const DeviceInfo &d = devices_[size_t(device)];
    const Mode mode = name == "EXTEST" ? Mode::Extest : name == "BYPASS" ? Mode::Bypass : Mode::Sample;
    if (!d.bsdl)
        return setStatus(tr("Zuerst dem Chip eine BSDL-Datei zuordnen"));
    if (mode == d.mode)
        return;
    if (mode == Mode::Extest && d.bsdl->opcode("EXTEST").empty())
        return setStatus(tr("Die BSDL-Datei von Chip %1 kennt kein EXTEST").arg(device));
    if (mode == Mode::Extest && (danger_.active() || danger_.busy()))
        return setStatus(tr("Zuerst im roten Bereich zurück zum Originalprogramm"));
    if (mode == Mode::Extest)
        watchLine(-1);
    busy_ = true;
    emit stateChanged();
    const size_t cells = d.bsdl->cells.size();
    worker_.post([=, this] {
        QString error;
        Bits drive;
        std::vector<Bits> now;
        try {
            Chain *c = worker_.chain();
            if (!c || size_t(device) >= c->devices().size())
                throw ChainError("chain changed");
            if (mode == Mode::Extest) {
                if (c->devices()[size_t(device)].mode == Mode::Bypass)
                    c->setMode(size_t(device), Mode::Sample);
                // The outputs keep what the chip drives right now.
                const Sample s = c->sample();
                if (s.status != SampleStatus::Ok || s.boundary.at(size_t(device)).size() != cells)
                    throw ChainError(s.message.empty() ? "the chip does not answer" : s.message);
                drive = s.boundary[size_t(device)];
                c->setDrive(size_t(device), drive);
            }
            c->setMode(size_t(device), mode);
            if (const Sample s = c->sample(); s.status == SampleStatus::Ok)
                now = s.boundary;
            worker_.forgetLast();
        } catch (const std::exception &e) {
            error = readable(e.what());
        }
        runIn(this, [=, this] {
            busy_ = false;
            emit stateChanged();
            if (state_ == "idle" || size_t(device) >= devices_.size())
                return;
            if (!error.isEmpty())
                return setStatus(error);
            DeviceInfo &info = devices_[size_t(device)];
            info.mode = mode;
            info.drive = drive;
            if (mode == Mode::Bypass && !running_)
                for (PinEntry &p : model_.pins)
                    if (p.device == device)
                        p.known = false;
            if (!running_ && now.size() == devices_.size())
                for (PinEntry &p : model_.pins) {
                    const Bits &bits = now[size_t(p.device)];
                    const DeviceInfo &x = devices_[size_t(p.device)];
                    if (!x.bsdl || bits.size() != x.bsdl->cells.size())
                        continue;
                    p.state = decodePin(*x.bsdl, p.map, bits);
                    if (x.mode == Mode::Extest)
                        p.state.output = decodePin(*x.bsdl, p.map, x.drive).output;
                    p.known = true;
                }
            model_.touchAll();
            waves_.touchAll();
            waves_.touchDrivable();
            emit devicesChanged();
            setStatus(mode == Mode::Extest ? tr("Chip %1: ProperProbe treibt jetzt seine Pins (EXTEST). Zurück mit Beobachten, JTAG-Reset oder Trennen").arg(device)
                      : mode == Mode::Bypass ? tr("Chip %1 wird ausgelassen (BYPASS)").arg(device)
                                             : tr("Chip %1 wird wieder beobachtet (SAMPLE)").arg(device));
        });
    });
}

bool Session::setDriven(int i, char value)
{
    if (!drivable(i))
        return false;
    const PinEntry &p = pin(i);
    DeviceInfo &d = devices_[size_t(p.device)];
    const int out = p.map.outputCell;
    const Cell &c = d.bsdl->cells[size_t(out)];
    const int control = c.controlCell ? *c.controlCell : -1;
    Bits &b = d.drive;
    const bool on = control < 0 || b[size_t(control)] != c.disableValue;
    if (value == 't')
        value = (on ? b[size_t(out)] != 0 : p.state.input.value_or(false)) ? '0' : '1';
    if (value == 'Z') {
        if (control < 0)
            return false;
        b[size_t(control)] = uint8_t(c.disableValue);
        return true;
    }
    b[size_t(out)] = value == '1';
    if (control >= 0 && control != out) // with its own cell as control, 1 only lets go
        b[size_t(control)] = uint8_t(!c.disableValue);
    return true;
}

void Session::sendDrive(int device)
{
    const Bits bits = devices_[size_t(device)].drive;
    const bool running = running_;
    worker_.post([=, this] {
        Chain *c = worker_.chain();
        if (!c || size_t(device) >= c->devices().size() || c->devices()[size_t(device)].mode != Mode::Extest)
            return;
        std::vector<Bits> now;
        try {
            c->setDrive(size_t(device), bits);
            if (!running) // otherwise the next sample takes it along
                if (const Sample s = c->sample(); s.status == SampleStatus::Ok)
                    now = s.boundary;
        } catch (const std::exception &) {
            return; // the next sample reports the problem
        }
        if (now.empty())
            return;
        runIn(this, [=, this] {
            if (running_ || now.size() != devices_.size())
                return;
            for (PinEntry &p : model_.pins) {
                const DeviceInfo &x = devices_[size_t(p.device)];
                const Bits &b = now[size_t(p.device)];
                if (p.device != device || !x.bsdl || b.size() != x.bsdl->cells.size())
                    continue;
                p.state = decodePin(*x.bsdl, p.map, b);
                if (x.mode == Mode::Extest)
                    p.state.output = decodePin(*x.bsdl, p.map, x.drive).output;
                p.known = true;
            }
            model_.touchAll();
            waves_.touchAll();
        });
    });
}

void Session::drivePin(int i, const QString &value)
{
    if (i < 0 || i >= int(model_.pins.size()))
        return;
    const char v = value == "0" ? '0' : value == "1" ? '1' : value == "Z" ? 'Z' : 't';
    if (!drivable(i))
        return setStatus(tr("%1 kann nicht getrieben werden, dazu den Chip auf Treiben (EXTEST) stellen").arg(pin(i).label()));
    if (!setDriven(i, v))
        return setStatus(tr("%1 hat keinen abschaltbaren Treiber, Z geht nicht").arg(pin(i).label()));
    const PinEntry &p = pin(i);
    sendDrive(p.device);
    // Pins that share the enable bit are switched on and off with it.
    const auto &cells = devices_[size_t(p.device)].bsdl->cells;
    const auto control = cells[size_t(p.map.outputCell)].controlCell;
    int shared = 0;
    for (const PinEntry &o : model_.pins)
        if (&o != &p && o.device == p.device && o.map.outputCell >= 0 && control && *control != p.map.outputCell
            && cells[size_t(o.map.outputCell)].controlCell == control)
            ++shared;
    const QString what = v == 't' ? tr("umgeschaltet") : v == 'Z' ? tr("hochohmig") : tr("auf %1").arg(v);
    setStatus(shared ? tr("%1 %2  ·  die Freigabe gilt auch für %3 weitere Pins").arg(p.label(), what).arg(shared)
                     : tr("%1 %2").arg(p.label(), what));
}

bool Session::driveBus(int row, const QString &value)
{
    if (row < 0 || row >= waves_.count())
        return false;
    const WaveRow &w = waves_.rows[size_t(row)];
    const std::vector<int> pins = w.isBus() ? w.pins : std::vector<int>{w.pin};
    for (int p : pins)
        if (!drivable(p)) {
            setStatus(tr("%1 kann nicht getrieben werden, dazu den Chip auf Treiben (EXTEST) stellen").arg(pin(p).label()));
            return false;
        }
    QString text = value.trimmed().toUpper();
    if (text.startsWith("0X"))
        text = text.mid(2);
    std::vector<char> levels;
    if (text == "Z") {
        levels.assign(pins.size(), 'Z');
    } else {
        const bool short_ = !text.isEmpty() && text.size() <= int((pins.size() + 3) / 4);
        bool ok = false;
        const quint64 v = text.toULongLong(&ok, 16);
        if (!short_ || !ok || (pins.size() < 64 && v >> pins.size())) {
            setStatus(tr("%1 passt nicht in %2 Bit").arg(value).arg(pins.size()));
            return false;
        }
        for (size_t k = 0; k < pins.size(); ++k) // most significant first
            levels.push_back((v >> (pins.size() - 1 - k)) & 1 ? '1' : '0');
    }
    const auto saved = devices_;
    for (size_t k = 0; k < pins.size(); ++k)
        if (!setDriven(pins[k], levels[k])) {
            devices_ = saved; // all or nothing
            setStatus(tr("%1 hat keinen abschaltbaren Treiber, Z geht nicht").arg(pin(pins[k]).label()));
            return false;
        }
    std::set<int> devices;
    for (int p : pins)
        devices.insert(pin(p).device);
    for (int d : devices)
        sendDrive(d);
    const QString name = w.isBus() ? w.name : pin(w.pin).label();
    QStringList &h = busHistory_[name];
    h.removeAll(text);
    h.prepend(text);
    while (h.size() > 8)
        h.removeLast();
    setStatus(tr("%1 = %2").arg(name, text));
    return true;
}

QStringList Session::busHistory(int row) const
{
    if (row < 0 || row >= waves_.count())
        return {};
    const WaveRow &w = waves_.rows[size_t(row)];
    const auto it = busHistory_.find(w.isBus() ? w.name : pin(w.pin).label());
    return it == busHistory_.end() ? QStringList() : it->second;
}

void Session::driveSafe(int device)
{
    if (device < 0 || device >= int(devices_.size()))
        return;
    DeviceInfo &d = devices_[size_t(device)];
    if (d.mode != Mode::Extest || d.drive.size() != d.bsdl->cells.size())
        return setStatus(tr("Zuerst den Chip auf Treiben (EXTEST) stellen"));
    int set = 0;
    for (size_t i = 0; i < d.drive.size(); ++i)
        if (const char safe = d.bsdl->cells[i].safe; safe == '0' || safe == '1') {
            d.drive[i] = safe == '1';
            ++set;
        }
    sendDrive(device);
    setStatus(tr("Chip %1: %2 Zellen auf den sicheren Wert aus der BSDL-Datei gesetzt").arg(device).arg(set));
}

void Session::driveAllZ(int device)
{
    if (device < 0 || device >= int(devices_.size()))
        return;
    DeviceInfo &d = devices_[size_t(device)];
    if (d.mode != Mode::Extest || d.drive.size() != d.bsdl->cells.size())
        return setStatus(tr("Zuerst den Chip auf Treiben (EXTEST) stellen"));
    for (const Cell &c : d.bsdl->cells)
        if (c.controlCell && (c.function == CellFunction::Output3 || c.function == CellFunction::Output2 || c.function == CellFunction::Bidir))
            d.drive[size_t(*c.controlCell)] = uint8_t(c.disableValue);
    sendDrive(device);
    setStatus(tr("Chip %1: alle abschaltbaren Ausgänge hochohmig").arg(device));
}

void Session::jtagReset()
{
    if (state_ == "idle" || busy_)
        return;
    worker_.post([this] {
        try {
            if (Chain *c = worker_.chain())
                c->release();
        } catch (const std::exception &) {
            // the next sample reports the problem
        }
        worker_.forgetLast();
    });
    for (DeviceInfo &d : devices_)
        if (d.mode == Mode::Extest) {
            d.mode = Mode::Sample;
            d.drive.clear();
        }
    model_.touchAll();
    waves_.touchDrivable();
    emit devicesChanged();
    setStatus(tr("JTAG-Reset: alle Chips arbeiten wieder selbst"));
}

void Session::rescan()
{
    if (state_ == "idle" || busy_)
        return;
    QJsonObject o = projectJson(QDir::root());
    o["path"] = QDir::rootPath() + "rescan.pprobe";
    o["name"] = projectName_;
    o["rescan"] = true;
    const QString id = adapterId_, serial = serial_;
    const double hz = frequency_;
    pending_ = o;
    if (id == "demo")
        openDemo();
    else
        openAdapter(id, serial, hz);
    if (!busy_)
        pending_ = {};
}

QVariantMap Session::deviceDetails(int device) const
{
    if (device < 0 || device >= int(devices_.size()))
        return {};
    const DeviceInfo &d = devices_[size_t(device)];
    QVariantMap m = devices()[device].toMap();
    m["index"] = device;
    m["path"] = d.file;
    if (d.idcode) {
        const uint32_t id = *d.idcode;
        m["version"] = int(id >> 28);
        m["part"] = "0x" + QString::number((id >> 12) & 0xffff, 16).rightJustified(4, '0').toUpper();
        const uint32_t maker = (id >> 1) & 0x7ff;
        m["makerCode"] = tr("Bank %1, Nummer 0x%2").arg((maker >> 7) + 1).arg(QString::number(maker & 0x7f, 16).rightJustified(2, '0').toUpper());
    }
    if (!d.bsdl)
        return m;
    const Bsdl &b = *d.bsdl;
    m["boundaryLength"] = b.boundaryLength;
    m["irCapture"] = QString::fromStdString(b.irCapture);
    QStringList instructions, warnings;
    for (const auto &[name, codes] : b.opcodes) {
        QStringList c;
        for (const std::string &code : codes)
            c << QString::fromStdString(code);
        instructions << QString::fromStdString(name) + "  " + c.join(", ");
    }
    for (const std::string &w : b.warnings)
        warnings << QString::fromStdString(w);
    m["instructions"] = instructions;
    m["warnings"] = warnings;
    int inputs = 0, outputs = 0, controls = 0, internal = 0;
    for (const Cell &c : b.cells)
        switch (c.function) {
        case CellFunction::Input:
        case CellFunction::Clock:
        case CellFunction::ObserveOnly: ++inputs; break;
        case CellFunction::Output2:
        case CellFunction::Output3: ++outputs; break;
        case CellFunction::Bidir: ++inputs; ++outputs; break;
        case CellFunction::Control:
        case CellFunction::ControlR: ++controls; break;
        case CellFunction::Internal: ++internal; break;
        }
    m["cells"] = QVariantMap{{"inputs", inputs}, {"outputs", outputs}, {"controls", controls}, {"inner", internal}};
    int observable = 0, fixed = 0;
    for (const PinEntry &p : model_.pins)
        if (p.device == device)
            ++(p.fixed() ? fixed : observable);
    m["observable"] = observable;
    m["fixed"] = fixed;
    return m;
}

void Session::zeroChanges(int i)
{
    if (i < 0 || i >= int(model_.pins.size()))
        return;
    for (int t : {pin(i).inTrack, pin(i).outTrack})
        if (t >= 0)
            capture_.resetTransitions(t);
    model_.touch(i);
}

void Session::zeroAllChanges()
{
    for (int t = 0; t < int(capture_.tracks().size()); ++t)
        capture_.resetTransitions(t);
    model_.touchAll();
}

void Session::saveTrace(const QUrl &file)
{
    const QVariantList entries = jtagTrace();
    QString text = tr("JTAG-Mitschnitt von ProperProbe, älteste Befehle zuerst") + "\n\n";
    for (auto it = entries.crbegin(); it != entries.crend(); ++it) {
        const QVariantMap e = it->toMap();
        text += QString("%1 s  %2  %3×  %4\n").arg(e["time"].toDouble(), 0, 'f', 6).arg(e["kind"].toString())
                    .arg(e["count"].toULongLong()).arg(e["text"].toString());
        if (!e["tdi"].toString().isEmpty())
            text += "    TDI " + e["tdi"].toString() + "\n";
        if (!e["tdo"].toString().isEmpty())
            text += "    TDO " + e["tdo"].toString() + "\n";
    }
    QSaveFile f(file.toLocalFile());
    const QByteArray data = text.toUtf8();
    if (!f.open(QIODevice::WriteOnly) || f.write(data) < 0 || !f.commit())
        return setStatus(tr("Mitschnitt nicht gespeichert: %1").arg(f.errorString()));
    setStatus(tr("Mitschnitt gespeichert: %1").arg(QFileInfo(f.fileName()).fileName()));
}
