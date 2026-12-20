// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "package.h"
#include "session.h"

#include <QQuickPaintedItem>

// The chip from above, every pin in the colour of its level.
class PackageView : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(Session *session READ session WRITE setSession NOTIFY changed)
    Q_PROPERTY(int device READ device WRITE setDevice NOTIFY changed)
    Q_PROPERTY(bool usable READ usable NOTIFY changed)
    Q_PROPERTY(QString info READ info NOTIFY infoChanged) // pin under the mouse
    Q_PROPERTY(bool clickable READ clickable NOTIFY infoChanged)
public:
    explicit PackageView(QQuickItem *parent = nullptr);
    Session *session() const { return session_; }
    void setSession(Session *s);
    int device() const { return device_; }
    void setDevice(int d);
    bool usable() const { return layout_.perSide > 0; }
    QString info() const;
    bool clickable() const { return hovered_ >= 0 && pins_[size_t(hovered_)].entry >= 0; }
    Q_INVOKABLE void hover(double x, double y);
    Q_INVOKABLE void leave() { setHovered(-1); }
    // Shows or hides the waveforms of the pin under the mouse.
    Q_INVOKABLE void toggle();
    QPointF position(const QString &number) const;
    void paint(QPainter *p) override;
signals:
    void changed();
    void infoChanged();
protected:
    void geometryChange(const QRectF &now, const QRectF &before) override;
private:
    void rebuild();
    void arrange();
    double pinOffset(int at) const; // of a pin from the corner of the body
    void setHovered(int i);

    Session *session_ = nullptr;
    int device_ = -1, hovered_ = -1;
    std::vector<PackagePin> pins_;
    properprobe::PackageLayout layout_;
    std::vector<QRectF> rects_;
    QRectF body_;
    double pitch_ = 0;
};
