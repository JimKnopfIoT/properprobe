// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic

// Has to be ticked before something risky.
CheckBox {
    id: box
    indicator: Rectangle {
        x: box.leftPadding; anchors.verticalCenter: parent.verticalCenter
        width: 20; height: 20; radius: 6
        color: box.checked ? Pm5.alpha(Pm5.red, 0.3) : "transparent"
        border.color: Pm5.red
        Text { anchors.centerIn: parent; visible: box.checked; text: "✓"; color: Pm5.red; font.pixelSize: 14; font.bold: true }
    }
    contentItem: Text { leftPadding: box.indicator.width + 10; text: box.text; color: Pm5.text; font.pixelSize: 13; wrapMode: Text.WordWrap; verticalAlignment: Text.AlignVCenter }
}
