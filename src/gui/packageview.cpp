// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "packageview.h"

#include <QPainter>

#include <algorithm>

using namespace properprobe;

static const QColor Green("#28c76f"), Orange("#ff8a00"), Red("#ff4d4d"), Blue("#4db8ff"), Grey("#6b6f7a"), Dim("#9a9ca5");

PackageView::PackageView(QQuickItem *parent) : QQuickPaintedItem(parent) { setAntialiasing(true); }

void PackageView::setSession(Session *s)
{
    if (s == session_)
        return;
    if (session_)
        session_->disconnect(this);
    session_ = s;
    if (s) {
        connect(s, &Session::devicesChanged, this, &PackageView::rebuild);
        const auto refresh = [this] {
            if (isVisible()) {
                update();
                if (hovered_ >= 0)
                    emit infoChanged();
            }
        };
        connect(s, &Session::ticked, this, refresh);
        connect(s, &Session::valueTimeChanged, this, refresh);
        connect(s->roles(), &PinRoles::changed, this, refresh);
        connect(s->waves(), &WaveModel::countChanged, this, refresh);
        connect(s->waves(), &QAbstractItemModel::modelReset, this, refresh);
    }
    rebuild();
}

void PackageView::setDevice(int d)
{
    if (d == device_)
        return;
    device_ = d;
    rebuild();
}

void PackageView::rebuild()
{
    hovered_ = -1;
    pins_ = session_ ? session_->packagePins(device_) : std::vector<PackagePin>();
    std::vector<std::string> numbers;
    for (const PackagePin &p : pins_)
        numbers.push_back(p.number.toStdString());
    const QVariantMap d = session_ ? session_->devices().value(device_).toMap() : QVariantMap();
    layout_ = layoutPackage(numbers, d["package"].toString().toStdString(), PackageShape(d["shape"].toInt()));
    arrange();
    emit changed();
    emit infoChanged();
}

void PackageView::geometryChange(const QRectF &now, const QRectF &before)
{
    QQuickPaintedItem::geometryChange(now, before);
    arrange();
}

void PackageView::arrange()
{
    rects_.assign(pins_.size(), {});
    body_ = {};
    const double w = width(), h = height();
    const int n = layout_.perSide;
    update();
    if (!n || w <= 0 || h <= 0)
        return;
    if (layout_.shape == PackageShape::Grid) {
        const int rows = int(layout_.rows.size());
        pitch_ = std::min({(w - 60) / n, (h - 60) / rows, 80.0});
        body_ = QRectF((w - n * pitch_) / 2, (h - rows * pitch_) / 2, n * pitch_, rows * pitch_);
    } else {
        // Room for the signal names outside
        const double side = std::min(w, h) - 270, high = layout_.shape == PackageShape::Dual ? h - 30 : side;
        const double tall = std::clamp(n * 40 / .94, 120.0, std::max(120.0, high));
        const double wide = layout_.shape == PackageShape::Dual ? std::min(tall, 220.0) : tall;
        pitch_ = tall * .94 / n;
        body_ = QRectF((w - wide) / 2, (h - tall) / 2, wide, tall);
    }
    const double lead = 14, thick = pitch_ * .62;
    for (size_t i = 0; i < pins_.size(); ++i) {
        const PackagePlace &p = layout_.places[i];
        QRectF &r = rects_[i];
        switch (p.side) {
        case PackagePlace::Ball:
            r = QRectF(0, 0, pitch_ * .72, pitch_ * .72);
            r.moveCenter({body_.left() + (p.at + .5) * pitch_, body_.top() + (p.row + .5) * pitch_});
            break;
        case PackagePlace::Left: r = QRectF(body_.left() - lead, body_.top() + pinOffset(p.at), lead, thick); break;
        case PackagePlace::Right: r = QRectF(body_.right(), body_.top() + pinOffset(p.at), lead, thick); break;
        case PackagePlace::Top: r = QRectF(body_.left() + pinOffset(p.at), body_.top() - lead, thick, lead); break;
        case PackagePlace::Bottom: r = QRectF(body_.left() + pinOffset(p.at), body_.bottom(), thick, lead); break;
        case PackagePlace::Center:
            r = QRectF(0, 0, body_.width() * .35, body_.width() * .35);
            r.moveCenter(body_.center());
            break;
        case PackagePlace::Nowhere: break;
        }
    }
}

double PackageView::pinOffset(int at) const { return body_.height() * .03 + at * pitch_ + pitch_ * .19; }

QPointF PackageView::position(const QString &number) const
{
    for (size_t i = 0; i < pins_.size(); ++i)
        if (pins_[i].number == number)
            return rects_[i].center();
    return {};
}

void PackageView::setHovered(int i)
{
    if (i == hovered_)
        return;
    hovered_ = i;
    emit infoChanged();
    update();
}

void PackageView::hover(double x, double y)
{
    // The gaps between narrow pins belong to the next pin.
    const double extra = layout_.shape == PackageShape::Grid ? pitch_ * .14 : pitch_ * .19;
    int hit = -1;
    for (size_t i = 0; i < rects_.size() && hit < 0; ++i)
        if (!rects_[i].isEmpty() && rects_[i].adjusted(-extra, -extra, extra, extra).contains(x, y))
            hit = int(i);
    setHovered(hit);
}

void PackageView::toggle()
{
    if (clickable())
        session_->toggleWave(pins_[size_t(hovered_)].entry);
}

QString PackageView::info() const
{
    if (hovered_ < 0)
        return {};
    const PackagePin &p = pins_[size_t(hovered_)];
    QString s = tr("Pin %1").arg(p.number);
    if (p.entry < 0)
        return s + "  ·  " + p.port + "  ·  " + tr("nicht beobachtbar");
    const PinEntry &e = session_->pin(p.entry);
    s += "  ·  " + e.label();
    if (!e.alias.isEmpty())
        s += " (" + p.port + ")";
    if (e.inTrack >= 0)
        s += "  ·  " + tr("ein %1").arg(QString::fromUtf8(toString(session_->level(p.entry, false))));
    if (e.outTrack >= 0)
        s += "  ·  " + tr("aus %1").arg(QString::fromUtf8(toString(session_->level(p.entry, true))));
    const Session::PinUseText use = session_->pinUse(p.entry);
    if (const QString detail = session_->pinUseDetail(p.entry); !detail.isEmpty())
        s += "  ·  " + detail;
    else if (!use.text.isEmpty())
        s += "  ·  " + (use.source == Session::PinUseText::Possible ? tr("möglich: %1").arg(use.text) : use.text);
    return s;
}

void PackageView::paint(QPainter *p)
{
    if (!session_ || !usable() || body_.isEmpty())
        return;
    const bool grid = layout_.shape == PackageShape::Grid;
    QFont font = p->font();
    font.setFamilies({"Fira Sans", "Noto Sans"});
    const auto size = [&](double px) {
        font.setPixelSize(std::max(1, int(px)));
        p->setFont(font);
    };

    p->setPen(QPen(QColor(40, 199, 111, 90), 1.2));
    p->setBrush(QColor(255, 255, 255, 10));
    p->drawRoundedRect(grid ? body_.adjusted(-4, -4, 4, 4) : body_, 8, 8);
    if (grid) {
        size(std::clamp(pitch_ * .45, 7.0, 12.0));
        p->setPen(Grey);
        const int step = pitch_ < 14 ? 2 : 1;
        for (int c = 0; c < layout_.perSide; c += step)
            p->drawText(QRectF(body_.left() + c * pitch_ - 10, body_.top() - 24, pitch_ + 20, 16), Qt::AlignCenter, QString::number(c + 1));
        for (size_t r = 0; r < layout_.rows.size(); r += size_t(step))
            p->drawText(QRectF(body_.left() - 36, body_.top() + double(r) * pitch_, 26, pitch_), Qt::AlignRight | Qt::AlignVCenter,
                        QString::fromStdString(layout_.rows[r]));
    }

    for (size_t i = 0; i < pins_.size(); ++i) {
        const QRectF &r = rects_[i];
        if (r.isEmpty())
            continue;
        const PackagePin &pin = pins_[i];
        const PackagePlace::Side side = layout_.places[i].side;
        QColor line = Grey, fill = Grey;
        line.setAlpha(130);
        fill.setAlpha(35);
        bool inWaves = false;
        QString name = pin.port;
        if (pin.entry >= 0) {
            const PinEntry &e = session_->pin(pin.entry);
            const Level out = e.outTrack >= 0 ? session_->level(pin.entry, true) : Level::Z;
            const Level level = e.inTrack >= 0 ? session_->level(pin.entry, false) : out;
            const QColor on = isHigh(out) || isLow(out) ? Orange : Green; // who drives the pin
            line = level == Level::Gap ? Red : isHigh(level) || isLow(level) ? on : Blue;
            fill = line;
            fill.setAlpha(isHigh(level) ? 230 : 25);
            inWaves = session_->waves()->hasPin(pin.entry);
            name = e.label();
        }
        p->setPen(QPen(line, 1.2));
        p->setBrush(fill);
        if (side == PackagePlace::Ball)
            p->drawEllipse(r);
        else
            p->drawRoundedRect(r, 2, 2);
        if (inWaves || int(i) == hovered_) {
            p->setPen(QPen(int(i) == hovered_ ? QColor(Qt::white) : QColor("#b58cff"), 1.4));
            p->setBrush(Qt::NoBrush);
            const QRectF ring = r.adjusted(-2.5, -2.5, 2.5, 2.5);
            if (side == PackagePlace::Ball)
                p->drawEllipse(ring);
            else
                p->drawRoundedRect(ring, 3, 3);
        }

        p->setPen(pin.entry >= 0 ? QColor(Qt::white) : Grey);
        if (side == PackagePlace::Ball || side == PackagePlace::Center) {
            if (side == PackagePlace::Ball && pitch_ < 46)
                continue;
            size(9);
            const QRectF box = side == PackagePlace::Ball ? QRectF(r.center().x() - pitch_ / 2, r.bottom() - 1, pitch_, 12) : r;
            p->drawText(box, Qt::AlignCenter, p->fontMetrics().elidedText(name, Qt::ElideRight, int(box.width())));
            continue;
        }
        // Number inside, name outside; turned by 90 degrees at the top and bottom
        const bool first = pin.number.toInt() == 1 || pin.number.toInt() % 10 == 0;
        const bool upright = side == PackagePlace::Top || side == PackagePlace::Bottom;
        const bool before = side == PackagePlace::Left || side == PackagePlace::Bottom; // name ends at the pin
        p->save();
        p->translate(r.center());
        if (upright)
            p->rotate(-90);
        const double edge = 7 + 5;
        const QRectF low(-edge - 96, -8, 96, 16), up(edge, -8, 96, 16);
        size(std::clamp(pitch_ * .75, 8.0, 12.0));
        if (pitch_ >= 11) {
            const double room = (upright ? (height() - body_.height()) / 2 : (width() - body_.width()) / 2) - 14 - 8;
            const QString text = p->fontMetrics().elidedText(name, Qt::ElideRight, int(std::min(room, 95.)));
            p->drawText(before ? low : up, Qt::AlignVCenter | (before ? Qt::AlignRight : Qt::AlignLeft), text);
            // Behind it what it is used for, as far as there is room
            const Session::PinUseText use = session_->pinUse(pin.entry);
            const double at = edge + p->fontMetrics().horizontalAdvance(text) + 6;
            const double left = std::min(upright ? room : 200., room) - (at - edge);
            if (!use.text.isEmpty() && left > 20) {
                p->setPen(use.source == Session::PinUseText::Possible || !use.used ? Grey : QColor("#b58cff"));
                size(std::clamp(pitch_ * .65, 8.0, 10.0));
                const QString what = use.source == Session::PinUseText::Possible ? use.text + "?" : use.text;
                p->drawText(QRectF(before ? -at - left : at, -8, left, 16), Qt::AlignVCenter | (before ? Qt::AlignRight : Qt::AlignLeft),
                            p->fontMetrics().elidedText(what, Qt::ElideRight, int(left)));
            }
        }
        if (pitch_ >= 11 || first) {
            p->setPen(Dim);
            size(std::clamp(pitch_ * .7, 8.0, 10.0));
            p->drawText(before ? up : low, Qt::AlignVCenter | (before ? Qt::AlignLeft : Qt::AlignRight), pin.number);
        }
        p->restore();
    }
}
