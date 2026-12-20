// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

Card {
    id: root
    accent: Pm5.orange
    visible: session.watch.count > 0
    implicitHeight: 92
    ListView {
        anchors { fill: parent; margins: 10 }
        orientation: ListView.Horizontal
        spacing: 8
        clip: true
        model: session.watch
        delegate: Rectangle {
            id: cell
            required property int pin
            required property string label
            required property string inValue
            required property string outValue
            required property double changes
            readonly property string value: inValue || outValue
            readonly property color tone: value === "1" ? (inValue ? Pm5.green : Pm5.orange) : Pm5.level(value)
            width: 190; height: ListView.view.height; radius: 12
            color: Pm5.alpha(tone, value === "1" ? 0.12 : 0.04)
            border.color: Pm5.alpha(tone, 0.5)
            Text {
                x: 12; y: 8; width: parent.width - 36; elide: Text.ElideRight
                text: cell.label; color: Pm5.dim; font.pixelSize: 12
            }
            Text {
                anchors { right: parent.right; rightMargin: 9 }
                y: 5
                text: "✕"; color: close.hovered ? Pm5.red : Pm5.grey; font.pixelSize: 12
                HoverHandler { id: close; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: session.toggleWatch(cell.pin) }
            }
            Text {
                anchors { left: parent.left; leftMargin: 12; bottom: parent.bottom; bottomMargin: 5 }
                text: cell.value; color: cell.tone
                font.pixelSize: cell.value.length > 1 ? 20 : 30; font.weight: Font.ExtraLight
            }
            Column {
                anchors { right: parent.right; rightMargin: 12; bottom: parent.bottom; bottomMargin: 7 }
                Text { anchors.right: parent.right; text: cell.changes; color: Pm5.text; font.pixelSize: 17; font.weight: Font.Light }
                Text { anchors.right: parent.right; text: qsTr("Wechsel"); color: Pm5.grey; font.pixelSize: 10 }
            }
        }
    }
}
