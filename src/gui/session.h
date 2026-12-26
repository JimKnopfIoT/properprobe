// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "buslog.h"
#include "models.h"
#include "danger.h"
#include "firmwareupdate.h"
#include "pinsearch.h"
#include "pinroles.h"
#include "queries.h"
#include "traffic.h"
#include "worker.h"

#include <QDir>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QSettings>
#include <QTimer>
#include <QUrl>

struct PackagePin {
    QString number, port;
    int entry = -1; // in the pin model, -1 if the pin cannot be observed
};

// Everything the user interface works with.
class Session : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY stateChanged) // idle, ready, running, lost, unplugged
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(bool demo READ demo NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString adapterName READ adapterName NOTIFY stateChanged)
    Q_PROPERTY(QVariantList adapters READ adapters NOTIFY adaptersChanged)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(double rate READ rate NOTIFY ticked)
    Q_PROPERTY(double beginTime READ beginTime NOTIFY ticked)
    Q_PROPERTY(double endTime READ endTime NOTIFY ticked)
    Q_PROPERTY(double valueTime READ valueTime WRITE setValueTime NOTIFY valueTimeChanged)
    Q_PROPERTY(QString bsdlFolder READ bsdlFolder NOTIFY bsdlFolderChanged)
    Q_PROPERTY(QString projectName READ projectName NOTIFY projectChanged)
    Q_PROPERTY(QString triggerState READ triggerState NOTIFY triggerChanged) // off, armed, fired, done
    Q_PROPERTY(double triggerTime READ triggerTime NOTIFY triggerChanged)    // < 0: none
    Q_PROPERTY(bool triggerUsable READ triggerUsable NOTIFY triggerChanged)
    Q_PROPERTY(double triggerBefore READ triggerBefore WRITE setTriggerBefore NOTIFY triggerChanged) // seconds
    Q_PROPERTY(double triggerAfter READ triggerAfter WRITE setTriggerAfter NOTIFY triggerChanged)
    Q_PROPERTY(QObject *busLog READ busLog CONSTANT)
    Q_PROPERTY(double frequency READ frequency NOTIFY stateChanged)
    Q_PROPERTY(QObject *queries READ queries CONSTANT)
    Q_PROPERTY(QObject *danger READ danger CONSTANT)
    Q_PROPERTY(QObject *pinSearch READ pinSearch CONSTANT)
    Q_PROPERTY(QObject *firmware READ firmware CONSTANT)
    Q_PROPERTY(PinRoles *roles READ roles CONSTANT)
    Q_PROPERTY(bool surveying READ surveying WRITE setSurveying NOTIFY surveyingChanged)
    Q_PROPERTY(PinFilter *pins READ pins CONSTANT)
    Q_PROPERTY(PinFilter *watch READ watch CONSTANT)
    Q_PROPERTY(WaveModel *waves READ waves CONSTANT)
public:
    explicit Session(QObject *parent = nullptr);
    ~Session() override { busLog_.cancel(); } // the worker may be waiting in it

    QString state() const { return state_; }
    bool busy() const { return busy_; }
    bool running() const { return running_; }
    bool demo() const { return adapterId_ == "demo"; }
    QString status() const { return status_; }
    QString adapterName() const { return adapterName_; }
    QVariantList adapters() const { return adapters_; }
    QVariantList devices() const;
    double rate() const { return rate_; }
    double beginTime() const { return capture_.empty() ? 0 : capture_.begin(); }
    double endTime() const { return capture_.end(); }
    double valueTime() const { return waves_.valueTime; }
    void setValueTime(double t);
    QString bsdlFolder() const { return settings_.value("bsdlFolder").toString(); }
    QString projectName() const { return projectName_; }
    QString triggerState() const { return triggerState_; }
    double triggerTime() const { return triggerTime_; }
    bool triggerUsable() const { return !triggerConditions().empty(); }
    double triggerBefore() const { return triggerBefore_; }
    double triggerAfter() const { return triggerAfter_; }
    void setTriggerBefore(double s);
    void setTriggerAfter(double s);
    QObject *busLog() { return &busLog_; }
    double frequency() const { return frequency_; }
    QObject *queries() { return &queries_; }
    QObject *danger() { return &danger_; }
    QObject *pinSearch() { return &pinSearch_; }
    QObject *firmware() { return &firmware_; }
    PinRoles *roles() { return &roles_; }
    bool surveying() const { return settings_.value("surveying", true).toBool(); }
    void setSurveying(bool on);
    PinFilter *pins() { return &pinFilter_; }
    PinFilter *watch() { return &watchFilter_; }
    WaveModel *waves() { return &waves_; }
    const properprobe::Capture &capture() const { return capture_; }
    const PinEntry &pin(int i) const { return model_.pins.at(size_t(i)); }
    // Now, or at the cursor.
    properprobe::Level level(int pin, bool output) const;
    std::vector<PackagePin> packagePins(int device) const;

    void languageChanged();
    // Searched for BSDL files in addition to bsdlFolder().
    void setSearchFolders(const QStringList &l) { searchFolders_ = l; }
    // Whether an adapter that disappears while recording is waited for, with
    // the state "unplugged". Otherwise the recording ends.
    void setReconnecting(bool on) { reconnecting_ = on; }
    Q_INVOKABLE void refreshAdapters();
    Q_INVOKABLE void openAdapter(const QString &id, const QString &serial, double frequency);
    Q_INVOKABLE void openDemo();
    Q_INVOKABLE void closeAdapter();
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    // Discards the recording and waits for the trigger.
    Q_INVOKABLE void armTrigger();
    Q_INVOKABLE void clear();
    Q_INVOKABLE void assignBsdl(int device, const QUrl &file);
    // Only changes the pin numbers, the recording goes on.
    Q_INVOKABLE void setPackage(int device, const QString &package);
    Q_INVOKABLE void setShape(int device, int shape);
    // Signal names from a .qsf, .ucf or .xdc file.
    Q_INVOKABLE void importNames(int device, const QUrl &file);
    Q_INVOKABLE void setBsdlFolder(const QUrl &folder);
    Q_INVOKABLE void toggleWave(int pin);
    Q_INVOKABLE void addWaves(const QList<int> &pins);
    Q_INVOKABLE void clearWaves();
    // Name, order (most significant first) and direction for these pins.
    Q_INVOKABLE QVariantMap suggestBus(const QList<int> &pins) const;
    Q_INVOKABLE QStringList labels(const QList<int> &pins) const;
    Q_INVOKABLE bool addBus(const QString &name, const QList<int> &pins, bool output);
    Q_INVOKABLE void toggleWatch(int pin);
    Q_INVOKABLE void rename(int pin, const QString &name);
    Q_INVOKABLE QVariantList jtagTrace() { return traffic::commands(worker_.trace(), chips()); }
    Q_INVOKABLE QVariantList jtagLive();
    Q_INVOKABLE void clearTrace() { worker_.trace().clear(); }
    // Watches a single pin as fast as possible, -1 ends it.
    Q_INVOKABLE void watchLine(int pin);
    Q_INVOKABLE QVariantMap lineReport() { return traffic::line(worker_); }
    Q_INVOKABLE QString pinLabel(int pin) const;
    Q_INVOKABLE QString pinFunction(int pin) const; // e.g. USART1_TX, empty if unknown
    // What it is used for at the cursor or now: read from the chip, seen in its
    // signal, or only possible.
    struct PinUseText {
        QString text;
        enum Source { Unknown, Possible, Seen, Read } source = Unknown;
        bool used = true; // false: switched off
    };
    PinUseText pinUse(int pin) const;
    QString pinUseDetail(int pin) const; // with its changes, empty if it was not read
    Q_INVOKABLE QStringList pinLabels() const;
    Q_INVOKABLE QVariantMap suggestI2c() const; // pins scl and sda, -1: unknown
    Q_INVOKABLE int findPin(const QString &label) const;
    Q_INVOKABLE void saveProject(const QUrl &file);
    Q_INVOKABLE void loadProject(const QUrl &file);
    Q_INVOKABLE void exportVcd(const QUrl &file);

    // SAMPLE, EXTEST or BYPASS. EXTEST starts with the values the chip drives now.
    Q_INVOKABLE void setInstruction(int device, const QString &name);
    // "0", "1", "Z" or "toggle", only for pins of a device in EXTEST.
    Q_INVOKABLE void drivePin(int pin, const QString &value);
    // Hex value, or "Z" for all drivers off.
    Q_INVOKABLE bool driveBus(int row, const QString &value);
    Q_INVOKABLE QStringList busHistory(int row) const;
    // Safe values from the BSDL file, or all drivers off.
    Q_INVOKABLE void driveSafe(int device);
    Q_INVOKABLE void driveAllZ(int device);
    // Resets the TAPs, so driven pins are given back to their chips.
    Q_INVOKABLE void jtagReset();
    // Detects the chain again and keeps the settings.
    Q_INVOKABLE void rescan();
    Q_INVOKABLE QVariantMap deviceDetails(int device) const;
    Q_INVOKABLE void zeroChanges(int pin);
    Q_INVOKABLE void zeroAllChanges();
    Q_INVOKABLE void saveTrace(const QUrl &file);

signals:
    void surveyingChanged();
    void stateChanged();
    void statusChanged();
    void adaptersChanged();
    void devicesChanged();
    void bsdlFolderChanged();
    void projectChanged();
    void valueTimeChanged();
    void ticked();
    void triggerChanged();
    void triggerDone(double from, double to);
    void recordingCleared();

private:
    friend class GuiTest;
    struct DeviceInfo {
        std::optional<uint32_t> idcode;
        int irLength = 0;
        std::shared_ptr<const properprobe::Bsdl> bsdl;
        QString file, package; // empty package: the file's default
        int shape = 0;         // PackageShape
        properprobe::Mode mode = properprobe::Mode::Sample;
        properprobe::Bits drive; // in EXTEST
    };
    using Opener = std::function<std::unique_ptr<properprobe::Transport>(Worker &)>;
    std::vector<properprobe::Device> chips() const;
    static properprobe::Survey::Pin cellOf(const PinEntry &p);
    void connectChain(const QString &id, const QString &serial, double frequency, const QString &name, Opener open);
    void setDevices(std::vector<DeviceInfo> d);
    void checkBsdl(int device, std::vector<DeviceInfo> d);
    void rebuildPins();
    void applyProject();
    QJsonObject rowToJson(const WaveRow &w) const;
    std::optional<WaveRow> rowFromJson(const QJsonObject &o) const;
    void tick();
    void lost();
    void reconnect();
    void setStatus(const QString &s);
    void updateState(bool live);
    void pinsChanged(); // watch list or names
    bool drivable(int pin) const;
    // Sends the data of a device in EXTEST to the chain.
    void sendDrive(int device);
    // Changes cells of a device in EXTEST; false if a pin has no driver.
    bool setDriven(int pin, char value);
    QJsonObject projectJson(const QDir &base) const;
    std::vector<properprobe::TriggerCondition> triggerConditions() const;
    void setTriggerState(const QString &s, double time = -1);

    QSettings settings_;
    QString state_ = "idle", status_, adapterId_, serial_, adapterName_, projectName_;
    double frequency_ = 1e6;
    bool busy_ = false, running_ = false, loadedDemoWaves_ = false;
    QVariantList adapters_;
    std::vector<DeviceInfo> devices_;
    properprobe::Capture capture_;
    properprobe::Trigger trigger_;
    std::vector<properprobe::Level> levels_; // newest value of each track
    QString triggerState_ = "off";
    double triggerTime_ = -1, triggerBefore_ = 1, triggerAfter_ = 2;
    bool stopping_ = false;
    PinModel model_;
    PinFilter pinFilter_, watchFilter_;
    WaveModel waves_;
    QJsonObject pending_; // project waiting for its chain
    std::map<QString, QStringList> busHistory_; // by bus name, newest first
    QStringList searchFolders_;
    Opener opener_; // of the current adapter
    bool reconnecting_ = false, reconnectBusy_ = false;
    int connection_ = 0; // changes when an answer of reconnect() is no longer wanted
    QTimer timer_, reconnectTimer_;
    QElapsedTimer rateTimer_;
    long rateSamples_ = 0;
    double rate_ = 0;
    int ticks_ = 0;
    BusLog busLog_{worker_, [this](int i) {
        return i >= 0 && i < int(model_.pins.size()) ? cellOf(pin(i)) : properprobe::Survey::Pin{0, -1};
    }};
    Queries queries_{worker_, [this] { return chips(); }};
    PinSearch pinSearch_;
    FirmwareUpdate firmware_;
    PinRoles roles_{worker_, [this] { return chips(); }};
    Danger danger_{worker_, [this] { return chips(); }};
    Worker worker_; // last member: its thread ends before the rest goes away
};
