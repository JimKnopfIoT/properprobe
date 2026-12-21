// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

Rectangle {
    property string value
    property bool output: false
    property bool bus: false
    property bool drivable: false // the pin can be set, a click offers the values
    readonly property bool lit: bus ? /[0-9A-F]/.test(value) : value === "1"
    readonly property color tone: lit ? (output ? Pm5.orange : Pm5.green) : Pm5.level(value)
    visible: value.length > 0
    implicitWidth: Math.max(22, t.implicitWidth + 12)
    implicitHeight: 20
    radius: 10
    color: Pm5.alpha(tone, lit ? 0.25 : 0.08)
    border.width: drivable ? 2 : 1
    border.color: drivable ? Pm5.red : Pm5.alpha(tone, 0.6)
    Text {
        id: t
        anchors.centerIn: parent
        text: parent.value
        color: parent.tone
        font.pixelSize: 11
        font.bold: true
    }
}
