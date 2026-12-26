// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "models.h"
#include "traffic.h"

#include <QCoreApplication>
#include <QRegularExpression>

#include <algorithm>

using namespace properprobe;

static QString text(const char *s) { return QString::fromUtf8(s); }

Level PinEntry::level(bool output) const
{
    if (!known)
        return Level::Gap;
    if (output)
        return toLevel(state.output);
    return !state.input ? Level::Gap : *state.input ? Level::High : Level::Low;
}

QVariant PinModel::data(const QModelIndex &i, int role) const
{
    if (!i.isValid() || i.row() >= int(pins.size()))
        return {};
    const PinEntry &p = pins[size_t(i.row())];
    switch (role) {
    case PinRole: return i.row();
    case DeviceRole: return p.device;
    case Qt::DisplayRole:
    case LabelRole: return p.label();
    case PortRole: return QString::fromStdString(p.map.port);
    case NumberRole: {
        QStringList l;
        for (const auto &n : p.map.pins)
            l << QString::fromStdString(n);
        return l.join(' ');
    }
    case TypeRole:
        switch (p.map.mode) {
        case PortMode::In: return "in";
        case PortMode::Out: return "out";
        case PortMode::Buffer: return "out";
        case PortMode::InOut: return "inout";
        case PortMode::Linkage: return QCoreApplication::translate("PinModel", "fest");
        }
        return {};
    case InRole:
        return p.inTrack < 0 ? QString() : !p.known || !p.state.input ? text("–") : text(*p.state.input ? "1" : "0");
    case OutRole: return p.outTrack < 0 ? QString() : !p.known ? text("–") : text(toString(p.state.output));
    case CountRole: {
        qulonglong n = 0;
        for (int t : {p.inTrack, p.outTrack})
            if (t >= 0 && capture)
                n = std::max<qulonglong>(n, capture->tracks()[size_t(t)].transitions);
        return n;
    }
    case WatchedRole: return p.watched;
    case InWavesRole: return inWaves && inWaves(i.row());
    case FindingRole: return use ? use(i.row()) : traffic::name(p.finding);
    case FixedRole: return p.fixed();
    case DrivableRole: return drivable ? drivable(i.row()) : 0;
    }
    return {};
}

QHash<int, QByteArray> PinModel::roleNames() const
{
    return {{PinRole, "pin"},       {DeviceRole, "device"}, {LabelRole, "label"}, {PortRole, "port"},
            {NumberRole, "number"}, {TypeRole, "type"},     {InRole, "inValue"},  {OutRole, "outValue"},
            {CountRole, "changes"}, {WatchedRole, "watched"}, {InWavesRole, "inWaves"}, {FindingRole, "finding"},
            {FixedRole, "fixed"}, {DrivableRole, "drivable"}};
}

void PinModel::reset(std::vector<PinEntry> p)
{
    beginResetModel();
    pins = std::move(p);
    endResetModel();
}

void PinModel::touchAll()
{
    if (!pins.empty())
        emit dataChanged(index(0), index(int(pins.size()) - 1));
}

PinFilter::PinFilter(PinModel *m, bool watchedOnly, QObject *parent)
    : QSortFilterProxyModel(parent), model_(m), watchedOnly_(watchedOnly)
{
    setSourceModel(m);
    for (auto s : {&QAbstractItemModel::rowsInserted, &QAbstractItemModel::rowsRemoved})
        connect(this, s, this, &PinFilter::countChanged);
    connect(this, &QAbstractItemModel::modelReset, this, &PinFilter::countChanged);
}

void PinFilter::setText(const QString &t)
{
    if (t == text_)
        return;
    beginFilterChange();
    text_ = t;
    endFilterChange();
    emit changed();
}

void PinFilter::setActiveOnly(bool on)
{
    if (on == activeOnly_)
        return;
    beginFilterChange();
    activeOnly_ = on;
    endFilterChange();
    emit changed();
}

QList<int> PinFilter::pinIndexes() const
{
    QList<int> l;
    for (int i = 0; i < rowCount(); ++i)
        if (const int row = mapToSource(index(i, 0)).row(); !model_->pins[size_t(row)].fixed())
            l << row;
    return l;
}

bool PinFilter::matches(const QString &name, const QString &filter)
{
    static const QRegularExpression separator(R"(\s+OR\s+|\|)", QRegularExpression::CaseInsensitiveOption);
    bool any = false;
    for (const QString &part : filter.split(separator)) {
        const QString w = part.trimmed();
        if (w.isEmpty())
            continue;
        any = true;
        if (!w.contains('*')) {
            if (name.contains(w, Qt::CaseInsensitive))
                return true;
            continue;
        }
        QStringList pieces;
        for (const QString &s : w.split('*'))
            pieces << QRegularExpression::escape(s);
        const QRegularExpression re("\\A(?:" + pieces.join(".*") + ")\\z",
                                    QRegularExpression::CaseInsensitiveOption);
        if (re.match(name).hasMatch())
            return true;
    }
    return !any;
}

bool PinFilter::filterAcceptsRow(int row, const QModelIndex &) const
{
    const PinEntry &p = model_->pins[size_t(row)];
    if (watchedOnly_)
        return p.watched;
    if (activeOnly_ && model_->data(model_->index(row), PinModel::CountRole).toULongLong() == 0)
        return false;
    if (matches(p.label(), text_) || matches(QString::fromStdString(p.map.port), text_))
        return true;
    return std::any_of(p.map.pins.begin(), p.map.pins.end(), [&](const std::string &n) {
        return QString::fromStdString(n).compare(text_.trimmed(), Qt::CaseInsensitive) == 0;
    });
}

WaveModel::WaveModel(PinModel *pins, QObject *parent) : QAbstractListModel(parent), pins_(pins) {}

// Bus members without the wanted direction use the other one.
static bool usesOutput(const PinEntry &p, bool output) { return output ? p.outTrack >= 0 : p.inTrack < 0; }

std::vector<int> WaveModel::tracks(int row) const
{
    const WaveRow &w = rows[size_t(row)];
    std::vector<int> t;
    for (int pin : w.isBus() ? w.pins : std::vector<int>{w.pin}) {
        const PinEntry &p = pins_->pins[size_t(pin)];
        t.push_back(usesOutput(p, w.output) ? p.outTrack : p.inTrack);
    }
    return t;
}

QString WaveModel::busText(const WaveRow &w) const
{
    std::vector<Level> l;
    for (int pin : w.pins) {
        const PinEntry &p = pins_->pins[size_t(pin)];
        l.push_back(p.level(usesOutput(p, w.output)));
    }
    return QString::fromStdString(toString(busValue(l)));
}

TriggerKind &WaveModel::trigger(int row) const
{
    const WaveRow &w = rows[size_t(row)];
    PinEntry &p = pins_->pins[size_t(w.pin)];
    return w.output ? p.outTrigger : p.inTrigger;
}

void WaveModel::setTrigger(int row, int kind)
{
    if (row < 0 || row >= count() || rows[size_t(row)].isBus() || kind < 0 || kind > int(TriggerKind::Low))
        return;
    trigger(row) = TriggerKind(kind);
    emit dataChanged(index(row), index(row), {TriggerRole});
    emit triggersChanged();
}

bool WaveModel::setMatch(int row, const QString &pattern)
{
    if (row < 0 || row >= count() || !rows[size_t(row)].isBus())
        return false;
    WaveRow &w = rows[size_t(row)];
    const QString text = pattern.trimmed();
    if (text.isEmpty()) {
        w.match.clear();
    } else {
        const auto p = parseBusPattern(text.toStdString(), int(w.pins.size()));
        if (!p)
            return false;
        w.match = QString::fromStdString(p->text);
    }
    emit dataChanged(index(row), index(row), {MatchRole});
    emit triggersChanged();
    return true;
}

void WaveModel::clearTriggers()
{
    for (int r = 0; r < count(); ++r)
        setMatch(r, {});
    for (PinEntry &p : pins_->pins)
        p.inTrigger = p.outTrigger = TriggerKind::None;
    emit triggersChanged();
}

QVariant WaveModel::data(const QModelIndex &i, int role) const
{
    if (!i.isValid() || i.row() >= int(rows.size()))
        return {};
    const WaveRow &w = rows[size_t(i.row())];
    if (w.isBus()) {
        switch (role) {
        case FindingRole: return QString();
        case DrivableRole: {
            int least = 2;
            for (int pin : w.pins)
                least = std::min(least, pins_->drivable ? pins_->drivable(pin) : 0);
            return least;
        }
        case LabelRole: return w.name;
        case NumberRole: return pins_->pins[size_t(w.pins.front())].label() + " … " + pins_->pins[size_t(w.pins.back())].label();
        case OutputRole: return w.output;
        case PinRole: return -1;
        case TriggerRole: return 0;
        case MatchRole: return w.match;
        case BitsRole: return int(w.pins.size());
        case ValueRole:
            return valueTime < 0 ? busText(w)
                                 : QString::fromStdString(toString(busAt(*pins_->capture, tracks(i.row()), valueTime)));
        }
        return {};
    }
    const PinEntry &p = pins_->pins[size_t(w.pin)];
    switch (role) {
    case BitsRole: return 0;
    case MatchRole: return QString();
    case DrivableRole: return w.output && pins_->drivable ? pins_->drivable(w.pin) : 0;
    case FindingRole: return pins_->data(pins_->index(w.pin), PinModel::FindingRole);
    case LabelRole: return p.label();
    case NumberRole: return pins_->data(pins_->index(w.pin), PinModel::NumberRole);
    case OutputRole: return w.output;
    case PinRole: return w.pin;
    case TriggerRole: return int(trigger(i.row()));
    case ValueRole:
        if (valueTime >= 0)
            return text(toString(pins_->capture->at(track(i.row()), valueTime)));
        return pins_->data(pins_->index(w.pin), w.output ? PinModel::OutRole : PinModel::InRole);
    }
    return {};
}

QHash<int, QByteArray> WaveModel::roleNames() const
{
    return {{LabelRole, "label"}, {NumberRole, "number"}, {OutputRole, "output"}, {ValueRole, "value"},
            {PinRole, "pin"}, {TriggerRole, "trigger"}, {BitsRole, "bits"}, {MatchRole, "match"}, {FindingRole, "finding"},
            {DrivableRole, "drivable"}};
}

void WaveModel::setRows(std::vector<WaveRow> r)
{
    beginResetModel();
    rows = std::move(r);
    endResetModel();
    emit countChanged();
}

bool WaveModel::hasPin(int pin) const
{
    return std::any_of(rows.begin(), rows.end(), [&](const WaveRow &w) { return w.pin == pin; });
}

void WaveModel::addPin(int pin)
{
    const PinEntry &p = pins_->pins[size_t(pin)];
    for (bool output : {false, true}) {
        const WaveRow w{pin, output};
        if ((output ? p.outTrack : p.inTrack) < 0 || std::find(rows.begin(), rows.end(), w) != rows.end())
            continue;
        beginInsertRows({}, count(), count());
        rows.push_back(w);
        endInsertRows();
    }
    emit countChanged();
}

void WaveModel::addBus(WaveRow bus, int row)
{
    if (row < 0 || row > count())
        row = count();
    beginInsertRows({}, row, row);
    rows.insert(rows.begin() + row, std::move(bus));
    endInsertRows();
    emit countChanged();
}

void WaveModel::removePin(int pin)
{
    for (int i = count() - 1; i >= 0; --i)
        if (rows[size_t(i)].pin == pin)
            removeRow(i);
}

void WaveModel::removeRow(int row)
{
    if (row < 0 || row >= count())
        return;
    const int pin = rows[size_t(row)].pin;
    setTrigger(row, 0); // a condition must never be invisible
    setMatch(row, {});
    beginRemoveRows({}, row, row);
    rows.erase(rows.begin() + row);
    endRemoveRows();
    emit countChanged();
    if (pin >= 0)
        pins_->touch(pin);
}

void WaveModel::move(int from, int to)
{
    if (from == to || from < 0 || to < 0 || from >= count() || to >= count())
        return;
    beginMoveRows({}, from, from, {}, to > from ? to + 1 : to);
    const WaveRow w = rows[size_t(from)];
    rows.erase(rows.begin() + from);
    rows.insert(rows.begin() + to, w);
    endMoveRows();
}

void WaveModel::touchDrivable()
{
    if (count())
        emit dataChanged(index(0), index(count() - 1), {DrivableRole});
}

void WaveModel::touchAll()
{
    if (count())
        emit dataChanged(index(0), index(count() - 1), {ValueRole, FindingRole});
}
