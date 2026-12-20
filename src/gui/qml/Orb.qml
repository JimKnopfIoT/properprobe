// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Glowing lamp with rings running outwards while recording.
Item {
    id: root
    property color accent: Pm5.green
    property bool pulsing: false
    width: 64; height: 64
    Repeater {
        model: 6
        Rectangle {
            required property int index
            anchors.centerIn: parent
            width: 18 + index * 4; height: width; radius: width / 2
            color: Pm5.alpha(root.accent, 0.10)
        }
    }
    Rectangle {
        anchors.centerIn: parent
        width: 18; height: 18; radius: 9
        color: root.accent
    }
    Repeater {
        model: root.pulsing ? 2 : 0
        Rectangle {
            id: ring
            required property int index
            anchors.centerIn: parent
            width: 18; height: 18; radius: 9
            color: "transparent"
            border.width: 1; border.color: root.accent
            opacity: 0
            SequentialAnimation {
                running: true
                PauseAnimation { duration: ring.index * 700 }
                ParallelAnimation {
                    loops: Animation.Infinite
                    NumberAnimation { target: ring; property: "scale"; from: 1; to: 3.5; duration: 1400; easing.type: Easing.OutCubic }
                    NumberAnimation { target: ring; property: "opacity"; from: 0.7; to: 0; duration: 1400; easing.type: Easing.OutCubic }
                }
            }
        }
    }
}
