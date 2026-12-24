// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#include "items.h"

#include <QPainter>
#include <QPainterPath>
#include <QRandomGenerator>

#include <cmath>

using namespace properprobe;

static const QColor Green("#28c76f"), Orange("#ff8a00"), Blue("#4db8ff"), Grey("#6b6f7a");

void SpaceBackground::paint(QPainter *p)
{
    const QSize size = boundingRect().size().toSize();
    if (cache_.size() != size && !size.isEmpty()) {
        cache_ = QImage(size, QImage::Format_RGB32);
        struct C {
            float r, g, b;
        };
        const auto mix = [](C a, C b, float t) {
            return C{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
        };
        const auto nebula = [&](C bg, float dx, float dy, C inner, C outer, float strength) {
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d >= 1)
                return bg;
            const float a = d < .5f ? 1 : (1 - d) * 2;
            return mix(bg, d < .5f ? mix(inner, outer, d * 2) : mix(outer, {0, 0, 0}, d * 2 - 1), a * strength);
        };
        const float w = float(size.width()), h = float(size.height());
        QRandomGenerator rng(5);
        for (int y = 0; y < size.height(); ++y) {
            auto *line = reinterpret_cast<QRgb *>(cache_.scanLine(y));
            const float v = float(y) / h;
            const C base = v < .55f ? mix({35, 36, 41}, {23, 24, 32}, v / .55f)
                                    : mix({23, 24, 32}, {13, 14, 18}, (v - .55f) / .45f);
            for (int x = 0; x < size.width(); ++x) {
                const float u = float(x) / w;
                C c = nebula(base, (u - .10f) / .55f, (v - 1.0f) / .75f, {255, 122, 0}, {51, 21, 0}, .24f);
                c = nebula(c, (u - .90f) / .50f, (v - .05f) / .75f, {40, 199, 111}, {10, 51, 32}, .20f);
                // Noise of about one step hides the banding of dark gradients.
                const quint32 r = rng.generate();
                const float n = float(r & 0xffff) / 65536.f + float(r >> 16) / 65536.f - .5f;
                line[x] = qRgb(int(c.r + n), int(c.g + n), int(c.b + n));
            }
        }
        QPainter s(&cache_);
        s.setRenderHint(QPainter::Antialiasing);
        s.setPen(Qt::NoPen);
        for (int i = 0; i < 110; ++i) {
            s.setBrush(QColor(255, 255, 255, 30 + rng.bounded(110)));
            const double r = rng.bounded(100) < 85 ? .5 : 1;
            s.drawEllipse(QPointF(rng.bounded(size.width()), rng.bounded(size.height())), r, r);
        }
    }
    p->drawImage(0, 0, cache_);
}

WaveView::WaveView(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    connect(this, &WaveView::viewChanged, this, [this] { update(); });
}

void WaveView::setSession(Session *s)
{
    if (s == session_)
        return;
    session_ = s;
    connect(s, &Session::ticked, this, &WaveView::onTick);
    connect(s, &Session::triggerDone, this, &WaveView::showRange);
    connect(s, &Session::triggerChanged, this, [this] { update(); });
    connect(s, &Session::recordingCleared, this, [this] {
        start_ = 0;
        follow_ = true;
        clearCursors();
    });
    // The clicked row is gone or elsewhere.
    const auto rowsChanged = [this] {
        row_ = -1;
        emit viewChanged();
    };
    connect(s->waves(), &QAbstractItemModel::modelReset, this, rowsChanged);
    connect(s->waves(), &WaveModel::countChanged, this, rowsChanged);
    connect(s->waves(), &QAbstractItemModel::rowsMoved, this, rowsChanged);
    emit sessionChanged();
}

void WaveView::onTick()
{
    if (follow_) {
        const double t = std::max(session_->beginTime(), session_->endTime() - span_ * .97);
        if (t != start_) {
            start_ = t;
            emit viewChanged();
            return;
        }
    }
    update();
}

void WaveView::setStart(double t)
{
    follow_ = false;
    start_ = t;
    emit viewChanged();
}

void WaveView::setFollow(bool on)
{
    follow_ = on;
    emit viewChanged();
    if (on && session_)
        onTick();
}

void WaveView::zoom(double factor, double x)
{
    if (width() <= 0)
        return;
    const double t = toTime(x);
    const double span = std::clamp(span_ * factor, 50e-6, 36000.0);
    if (!follow_)
        start_ = t - x / width() * span;
    span_ = span;
    emit viewChanged();
    if (follow_ && session_)
        onTick();
}

void WaveView::setSpan(double s)
{
    if (!(s > 0))
        return;
    s = std::clamp(s, 50e-6, 36000.0);
    // Cursor A stays where it is, else the middle.
    const double at = cursorA_ >= start_ && cursorA_ <= start_ + span_ ? cursorA_ : start_ + span_ / 2;
    if (!follow_)
        start_ = at - (at - start_) / span_ * s;
    span_ = s;
    emit viewChanged();
    if (follow_ && session_)
        onTick();
}

bool WaveView::jumpEdge(bool forward)
{
    if (!session_)
        return false;
    WaveModel *w = session_->waves();
    std::vector<int> tracks;
    if (row_ >= 0 && row_ < w->count())
        tracks = w->tracks(row_);
    else
        for (int r = 0; r < w->count(); ++r)
            for (int t : w->tracks(r))
                tracks.push_back(t);
    const double from = cursorA_ >= 0 ? cursorA_ : start_ + span_ / 2;
    const double eps = 1e-9;
    double best = forward ? 1e300 : -1e300;
    const Capture &cap = session_->capture();
    // Only real edges: no change from or to a gap.
    const auto edge = [](const std::vector<Change> &c, long k) {
        return k > 0 && c[size_t(k)].level != Level::Gap && c[size_t(k - 1)].level != Level::Gap;
    };
    for (int t : tracks) {
        const auto &c = cap.tracks()[size_t(t)].changes;
        long k = cap.find(t, from);
        if (forward) {
            for (++k; k < long(c.size()); ++k)
                if (c[size_t(k)].time > from + eps && edge(c, k)) {
                    best = std::min(best, c[size_t(k)].time);
                    break;
                }
        } else {
            for (; k >= 0; --k)
                if (c[size_t(k)].time < from - eps && edge(c, k)) {
                    best = std::max(best, c[size_t(k)].time);
                    break;
                }
        }
    }
    if (std::abs(best) > 1e299)
        return false;
    cursorA_ = best;
    session_->setValueTime(best);
    if (best < start_ || best > start_ + span_) {
        follow_ = false;
        start_ = best - span_ / 2;
    }
    emit viewChanged();
    return true;
}

void WaveView::goTo(double t)
{
    if (!session_ || t < 0)
        return;
    follow_ = false;
    start_ = t - span_ / 2;
    cursorA_ = t;
    session_->setValueTime(t);
    emit viewChanged();
}

void WaveView::fit()
{
    if (!session_ || session_->capture().empty())
        return;
    showRange(session_->beginTime(), session_->endTime());
}

void WaveView::showRange(double from, double to)
{
    const double len = std::max(to - from, 1e-3);
    follow_ = false;
    span_ = len * 1.04;
    start_ = from - len * .02;
    emit viewChanged();
}

void WaveView::pan(double pixels)
{
    if (width() > 0)
        setStart(start_ - pixels / width() * span_);
}

void WaveView::placeCursor(double x, double y, bool second)
{
    double t = toTime(x);
    if (!second)
        row_ = -1;
    if (session_ && y > AxisHeight) {
        const int row = int((y - AxisHeight + scrollY_) / rowHeight_);
        WaveModel *w = session_->waves();
        if (row >= 0 && row < w->count()) {
            if (!second)
                row_ = row;
            const double clicked = t;
            double best = 9; // pixels
            for (int track : w->tracks(row)) {
                const auto &c = session_->capture().tracks()[size_t(track)].changes;
                const long i = session_->capture().find(track, clicked);
                for (long k : {i, i + 1})
                    if (k >= 0 && k < long(c.size())) {
                        const double d = std::abs(toX(c[size_t(k)].time) - x);
                        if (d < best) {
                            best = d;
                            t = c[size_t(k)].time;
                        }
                    }
            }
        }
    }
    (second ? cursorB_ : cursorA_) = std::max(t, 0.0);
    if (!second && session_)
        session_->setValueTime(cursorA_);
    emit viewChanged();
}

void WaveView::clearCursors()
{
    cursorA_ = cursorB_ = -1;
    row_ = -1;
    if (session_)
        session_->setValueTime(-1);
    emit viewChanged();
}

void WaveView::clearCursor(bool second)
{
    if (second) {
        cursorB_ = -1;
    } else {
        cursorA_ = -1;
        row_ = -1;
        if (session_)
            session_->setValueTime(-1);
    }
    emit viewChanged();
}

static QFont labelFont()
{
    QFont font;
    font.setFamilies({"Fira Sans", "Noto Sans"});
    font.setPixelSize(11);
    return font;
}

static QRectF labelBox(double x, double width, const QString &text)
{
    const double w = QFontMetrics(labelFont()).horizontalAdvance(text) + 16;
    return {std::clamp(x - w / 2, 0.0, std::max(0.0, width - w)), 4, w, 20};
}

QString WaveView::cursorText(bool second) const
{
    return (second ? "B  " : "A  ") + QString::number(second ? cursorB_ : cursorA_, 'f', 4) + " s   ✕";
}

QRectF WaveView::cursorLabel(bool second) const
{
    const double t = second ? cursorB_ : cursorA_, x = toX(t);
    return t < 0 || x < 0 || x > width() ? QRectF() : labelBox(x, width(), cursorText(second));
}

QString WaveView::cursorAt(double x, double y, bool onlyCross) const
{
    for (bool second : {false, true}) { // A is drawn over B
        const QRectF box = cursorLabel(second);
        if (box.contains(x, y))
            return !onlyCross || x > box.right() - 24 ? (second ? "B" : "A") : "";
    }
    if (onlyCross || y < AxisHeight)
        return {};
    const double a = cursorLabel(false).isEmpty() ? 1e9 : std::abs(toX(cursorA_) - x);
    const double b = cursorLabel(true).isEmpty() ? 1e9 : std::abs(toX(cursorB_) - x);
    return std::min(a, b) > 6 ? "" : a <= b ? "A" : "B";
}

void WaveView::paintRow(QPainter *p, int track, bool output, double top)
{
    const Capture &cap = session_->capture();
    const auto &c = cap.tracks()[size_t(track)].changes;
    if (c.empty())
        return;
    const QColor color = output ? Orange : Green;
    const double hi = top + rowHeight_ * .2, lo = top + rowHeight_ * .8, mid = (hi + lo) / 2;
    const double right = std::min(width(), toX(cap.end()));
    QPainterPath strong, weak, floating;
    QColor fill = color;
    fill.setAlpha(26);
    QColor dense = color;
    dense.setAlpha(110);

    double lastY = -1;
    for (size_t i = size_t(std::max(0L, cap.find(track, start_))); i < c.size(); ++i) {
        const double x0 = std::max(0.0, toX(c[i].time));
        if (x0 > right)
            break;
        // Several changes within one pixel become a solid bar.
        size_t k = i;
        while (k + 1 < c.size() && toX(c[k + 1].time) < x0 + 1)
            ++k;
        if (k > i + 1) {
            p->fillRect(QRectF(x0, hi, 1, lo - hi), dense);
            lastY = -1;
        }
        i = k;
        const double x1 = i + 1 < c.size() ? std::min(right, toX(c[i + 1].time)) : right;
        if (x1 <= x0)
            continue;
        const Level l = c[i].level;
        if (l == Level::Gap) {
            p->fillRect(QRectF(x0, hi, x1 - x0, lo - hi), QBrush(QColor(255, 77, 77, 70), Qt::BDiagPattern));
            lastY = -1;
            continue;
        }
        const bool high = isHigh(l), low = isLow(l);
        const double y = high ? hi : low ? lo : mid;
        QPainterPath &path = l == Level::High || l == Level::Low ? strong : high || low ? weak : floating;
        path.moveTo(x0, lastY < 0 ? y : lastY);
        path.lineTo(x0, y);
        path.lineTo(x1, y);
        if (high)
            p->fillRect(QRectF(x0, hi, x1 - x0, lo - hi), fill);
        lastY = y;
    }
    QColor glow = color;
    glow.setAlpha(45);
    p->setPen(QPen(glow, 5));
    p->drawPath(strong);
    p->setPen(QPen(color, 1.5));
    p->drawPath(strong);
    QColor soft = color;
    soft.setAlpha(170);
    p->setPen(QPen(soft, 1.3, Qt::DashLine));
    p->drawPath(weak);
    p->setPen(QPen(Grey, 1.3, Qt::DotLine));
    p->drawPath(floating);
}

void WaveView::paintBus(QPainter *p, const std::vector<int> &tracks, bool output, double top)
{
    const Capture &cap = session_->capture();
    if (cap.empty())
        return;
    const QColor color = output ? Orange : Green;
    const double hi = top + rowHeight_ * .2, lo = top + rowHeight_ * .8, mid = (hi + lo) / 2;
    const double right = std::min(width(), toX(cap.end()));
    QColor fill = color, dense = color, glow = color;
    fill.setAlpha(26);
    dense.setAlpha(110);
    glow.setAlpha(45);

    double t = std::max(start_, cap.begin());
    while (toX(t) < right) {
        const BusValue v = busAt(cap, tracks, t);
        double next = nextChange(cap, tracks, t);
        while (toX(next) < right && busAt(cap, tracks, next) == v) // for example High to Pull1
            next = nextChange(cap, tracks, next);
        const double x0 = toX(t), x1 = std::min(right, toX(next));
        if (x1 < x0 + 1 && x1 < right) { // too many changes for this zoom level
            p->fillRect(QRectF(x0, hi, 1, lo - hi), dense);
            t = std::max(next, toTime(x0 + 1));
            continue;
        }
        t = next;
        if (v.unknown) {
            p->fillRect(QRectF(x0, hi, x1 - x0, lo - hi), QBrush(QColor(255, 77, 77, 70), Qt::BDiagPattern));
            continue;
        }
        if (v.allFloating()) {
            p->setPen(QPen(Grey, 1.3, Qt::DotLine));
            p->drawLine(QPointF(x0, mid), QPointF(x1, mid));
            continue;
        }
        const double s = std::min(3.0, (x1 - x0) / 2);
        const QPolygonF shape{{x0, mid}, {x0 + s, hi}, {x1 - s, hi}, {x1, mid}, {x1 - s, lo}, {x0 + s, lo}};
        p->setBrush(fill);
        p->setPen(QPen(glow, 5));
        p->drawPolygon(shape);
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(color, 1.5));
        p->drawPolygon(shape);
        const QString text = QString::fromStdString(toString(v));
        if (p->fontMetrics().horizontalAdvance(text) + 8 < x1 - x0) {
            p->setPen(Qt::white);
            p->drawText(QRectF(x0, hi, x1 - x0, lo - hi), Qt::AlignCenter, text);
        }
    }
}

void WaveView::paint(QPainter *p)
{
    if (!session_ || width() <= 0)
        return;
    const double w = width(), h = height();
    p->setFont(labelFont());

    // Grid with 1-2-5 steps, at least 90 pixels apart
    const double raw = span_ * 90 / w, mag = std::pow(10, std::floor(std::log10(raw)));
    const double step = mag * (raw / mag <= 1 ? 1 : raw / mag <= 2 ? 2 : raw / mag <= 5 ? 5 : 10);
    const int digits = std::clamp(int(std::ceil(-std::log10(step) - 1e-9)), 0, 7);
    for (double n = std::ceil(start_ / step); n * step < start_ + span_; ++n) {
        const double x = std::round(toX(n * step)) + .5;
        p->setPen(QColor(255, 255, 255, 16));
        p->drawLine(QPointF(x, AxisHeight - 6), QPointF(x, h));
        if (n < 0)
            continue;
        p->setPen(QColor(255, 255, 255, 120));
        p->drawText(QRectF(x - 60, 4, 120, 18), Qt::AlignCenter, QString::number(n * step, 'f', digits) + " s");
    }
    p->setPen(QColor(255, 255, 255, 30));
    p->drawLine(QPointF(0, AxisHeight - .5), QPointF(w, AxisHeight - .5));

    p->save();
    p->setClipRect(QRectF(0, AxisHeight, w, h - AxisHeight));
    const WaveModel *waves = session_->waves();
    for (int r = std::max(0, int(scrollY_ / rowHeight_)); r < waves->count(); ++r) {
        const double top = AxisHeight + r * rowHeight_ - scrollY_;
        if (top > h)
            break;
        p->setPen(QColor(255, 255, 255, 12));
        p->drawLine(QPointF(0, top + rowHeight_ - .5), QPointF(w, top + rowHeight_ - .5));
        const WaveRow &row = waves->rows[size_t(r)];
        if (row.isBus())
            paintBus(p, waves->tracks(r), row.output, top);
        else
            paintRow(p, waves->track(r), row.output, top);
    }
    p->restore();

    const auto cursor = [&](double t, const QColor &c, const QString &text) {
        if (t < 0)
            return;
        const double x = toX(t);
        if (x < 0 || x > w)
            return;
        QColor glow = c;
        glow.setAlpha(50);
        p->setPen(QPen(glow, 5));
        p->drawLine(QPointF(x, AxisHeight), QPointF(x, h));
        p->setPen(QPen(c, 1.2));
        p->drawLine(QPointF(x, AxisHeight - 4), QPointF(x, h));
        const QRectF box = labelBox(x, w, text);
        p->setPen(Qt::NoPen);
        p->setBrush(c);
        p->drawRoundedRect(box, 10, 10);
        p->setPen(QColor("#0d0e12"));
        p->drawText(box, Qt::AlignCenter, text);
        p->setBrush(Qt::NoBrush);
    };
    cursor(session_->triggerTime(), QColor("#ff4d4d"), "T  " + QString::number(session_->triggerTime(), 'f', 4) + " s");
    cursor(cursorB_, QColor("#b58cff"), cursorText(true));
    cursor(cursorA_, Blue, cursorText(false));
}
