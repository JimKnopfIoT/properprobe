// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic

// Choice between a few texts.
Menu {
    id: menu
    property color accent: Pm5.green
    property var options: []
    property int current: -1
    signal picked(int choice)
    width: 190
    padding: 6
    background: Card { accent: menu.accent; color: Pm5.popup; radius: 12 }
    Repeater {
        model: menu.options
        MenuItem {
            id: item
            required property string modelData
            required property int index
            implicitHeight: 30
            contentItem: Text {
                text: item.modelData
                color: item.index === menu.current ? menu.accent : Pm5.text
                font.pixelSize: 13; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
            }
            background: Rectangle { radius: 8; color: item.highlighted ? Pm5.alpha(menu.accent, 0.16) : "transparent" }
            onTriggered: menu.picked(index)
        }
    }
}
