// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "session.h"

#include <QImage>
#include <QQuickPaintedItem>

// PM5 backdrop: dark gradient with a green and an orange nebula and stars.
class SpaceBackground : public QQuickPaintedItem {
    Q_OBJECT
public:
    using QQuickPaintedItem::QQuickPaintedItem;
    void paint(QPainter *p) override;
private:
    QImage cache_;
};

class WaveView : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(double start READ start WRITE setStart NOTIFY viewChanged)
    Q_PROPERTY(double span READ span WRITE setSpan NOTIFY viewChanged)
    Q_PROPERTY(int row READ row NOTIFY viewChanged) // of the last click, -1: none
    Q_PROPERTY(bool follow READ follow WRITE setFollow NOTIFY viewChanged)
    Q_PROPERTY(double cursorA READ cursorA NOTIFY viewChanged) // < 0: not set
    Q_PROPERTY(double cursorB READ cursorB NOTIFY viewChanged)
    Q_PROPERTY(double rowHeight MEMBER rowHeight_ NOTIFY viewChanged)
    Q_PROPERTY(double scrollY MEMBER scrollY_ NOTIFY viewChanged)
public:
    static constexpr double AxisHeight = 34;
    explicit WaveView(QQuickItem *parent = nullptr);
    Session *session() const { return session_; }
    void setSession(Session *s);
    double start() const { return start_; }
    void setStart(double t);
    double span() const { return span_; }
    // Keeps cursor A or the middle in place, or the end while following.
    void setSpan(double s);
    int row() const { return row_; }
    bool follow() const { return follow_; }
    void setFollow(bool on);
    double cursorA() const { return cursorA_; }
    double cursorB() const { return cursorB_; }
    Q_INVOKABLE void zoom(double factor, double x);
    Q_INVOKABLE void fit();
    void showRange(double from, double to);
    Q_INVOKABLE void pan(double pixels);
    // Snaps to an edge of the row under the mouse.
    Q_INVOKABLE void placeCursor(double x, double y, bool second);
    Q_INVOKABLE void clearCursors();
    Q_INVOKABLE void clearCursor(bool second);
    // The cursor whose label or line is there: "A", "B" or "". With onlyCross
    // only the cross in the label counts.
    Q_INVOKABLE QString cursorAt(double x, double y, bool onlyCross) const;
    // Moves cursor A to the next or previous edge, of the clicked row or of
    // all rows, and brings it into view. False if there is none.
    Q_INVOKABLE bool jumpEdge(bool forward);
    // Puts cursor A at that time, in the middle of the view.
    Q_INVOKABLE void goTo(double t);
    void paint(QPainter *p) override;
signals:
    void sessionChanged();
    void viewChanged();
private:
    void onTick();
    QString cursorText(bool second) const;
    QRectF cursorLabel(bool second) const; // empty if it is out of view
    double toX(double t) const { return (t - start_) / span_ * width(); }
    double toTime(double x) const { return start_ + x / width() * span_; }
    void paintBus(QPainter *p, const std::vector<int> &tracks, bool output, double top);
    void paintRow(QPainter *p, int track, bool output, double top);

    Session *session_ = nullptr;
    double start_ = 0, span_ = 10, cursorA_ = -1, cursorB_ = -1, rowHeight_ = 34, scrollY_ = 0;
    bool follow_ = true;
    int row_ = -1;
};
