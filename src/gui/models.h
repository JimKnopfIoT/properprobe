// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "bus.h"
#include "survey.h"
#include "trigger.h"

#include <QAbstractListModel>
#include <QSortFilterProxyModel>

struct PinEntry {
    int device = 0;
    properprobe::PinMap map;
    QString alias;
    int inTrack = -1, outTrack = -1; // capture tracks
    properprobe::PinState state;
    bool known = false; // state is valid
    bool watched = false;
    properprobe::TriggerKind inTrigger = properprobe::TriggerKind::None, outTrigger = properprobe::TriggerKind::None;

    properprobe::Survey::Finding finding; // what its signal looks like

    QString key() const { return QString::number(device) + ':' + QString::fromStdString(map.port); }
    properprobe::Level level(bool output) const; // newest value
    QString label() const { return alias.isEmpty() ? QString::fromStdString(map.port) : alias; }
    // Supply, analog and JTAG pins: listed, but without a cell to read.
    bool fixed() const { return !map.observable(); }
};

class PinModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Role { PinRole = Qt::UserRole + 1, DeviceRole, LabelRole, PortRole, NumberRole, TypeRole, InRole, OutRole,
                CountRole, WatchedRole, InWavesRole, FindingRole, FixedRole, DrivableRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : int(pins.size()); }
    QVariant data(const QModelIndex &i, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    void reset(std::vector<PinEntry> p);
    void touch(int row) { emit dataChanged(index(row), index(row)); }
    void touchAll();

    std::vector<PinEntry> pins;
    const properprobe::Capture *capture = nullptr;
    std::function<bool(int)> inWaves;
    std::function<QString(int)> use; // what the pin is known to be used for
    std::function<int(int)> drivable; // 0: no, 1: 0 and 1, 2: also Z
};

class PinFilter : public QSortFilterProxyModel {
    Q_OBJECT
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY changed)
    Q_PROPERTY(bool activeOnly READ activeOnly WRITE setActiveOnly NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int usable READ usable NOTIFY countChanged) // without fixed pins
public:
    PinFilter(PinModel *m, bool watchedOnly, QObject *parent);
    QString text() const { return text_; }
    void setText(const QString &t);
    bool activeOnly() const { return activeOnly_; }
    void setActiveOnly(bool on);
    int count() const { return rowCount(); }
    int usable() const { return int(pinIndexes().size()); }
    // Without fixed pins.
    Q_INVOKABLE QList<int> pinIndexes() const;
    // Words separated by OR or |; * is a wildcard.
    static bool matches(const QString &name, const QString &filter);
signals:
    void changed();
    void countChanged();
protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
private:
#if QT_VERSION < QT_VERSION_CHECK(6, 10, 0)
    void beginFilterChange() {}
    void endFilterChange() { invalidateFilter(); }
#endif
    PinModel *model_;
    bool watchedOnly_, activeOnly_ = false;
    QString text_;
};

// A single signal, or a bus if pins is set.
struct WaveRow {
    int pin = -1;
    bool output = false;
    QString name = {};
    std::vector<int> pins = {}; // most significant bit first
    QString match = {};         // bus value to trigger on, empty: none
    bool isBus() const { return !pins.empty(); }
    bool operator==(const WaveRow &) const = default;
};

class WaveModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum Role { LabelRole = Qt::UserRole + 1, NumberRole, OutputRole, ValueRole, PinRole, TriggerRole, BitsRole, MatchRole, FindingRole,
                DrivableRole };
    explicit WaveModel(PinModel *pins, QObject *parent);
    int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : int(rows.size()); }
    int count() const { return int(rows.size()); }
    QVariant data(const QModelIndex &i, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    void setRows(std::vector<WaveRow> r);
    void addPin(int pin);
    void addBus(WaveRow bus, int row = -1);
    void removePin(int pin);
    bool hasPin(int pin) const;
    int track(int row) const { return tracks(row).front(); }
    std::vector<int> tracks(int row) const;
    properprobe::TriggerKind &trigger(int row) const;
    void touchAll();
    void touchDrivable();
    Q_INVOKABLE void move(int from, int to);
    Q_INVOKABLE void removeRow(int row);
    Q_INVOKABLE void setTrigger(int row, int kind);
    // Only for buses, see parseBusPattern. Empty removes the condition.
    Q_INVOKABLE bool setMatch(int row, const QString &pattern);
    void clearTriggers();

    std::vector<WaveRow> rows;
    double valueTime = -1; // < 0: show the live value
signals:
    void countChanged();
    void triggersChanged();
private:
    QString busText(const WaveRow &w) const;
    PinModel *pins_;
};
