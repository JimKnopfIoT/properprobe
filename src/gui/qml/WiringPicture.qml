// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Shapes

// The pin headers of a JTAGulator above the 20-pin connector of an adapter,
// both seen from above with pin 1 at the upper right, and the wires to move.
Item {
    id: root
    property var pins: ({})     // channels as tdi, tdo, tck, tms, -1: unknown
    property bool swd: false    // then swclk and swdio
    property bool uart: false   // then txd and rxd
    property bool plug: true    // false: only the JTAGulator
    property int first: 0       // channels in use
    property int last: 23
    property bool husky: false
    property string level: ""
    readonly property var signalPins: !plug ? [] : uart ? [
        { name: "TXD", channel: pins.txd, pin: 2, color: Pm5.green },
        { name: "RXD", channel: pins.rxd, pin: 3, color: Pm5.blue }
    ] : swd ? [
        { name: "SWDIO", channel: pins.swdio, pin: 7, color: Pm5.violet },
        { name: "SWCLK", channel: pins.swclk, pin: 9, color: Pm5.orange }
    ] : [
        { name: "TDI", channel: pins.tdi, pin: 5, color: Pm5.blue },
        { name: "TMS", channel: pins.tms, pin: 7, color: Pm5.violet },
        { name: "TCK", channel: pins.tck, pin: 9, color: Pm5.orange },
        { name: "TDO", channel: pins.tdo, pin: 13, color: Pm5.green }
    ]
    readonly property color ground: "#d5d7de"
    readonly property color supply: "#ffd84d"
    readonly property int pitch: 42
    readonly property int size: 37
    readonly property real boardY: 70 // centre of the upper row
    readonly property real plugY: 262
    readonly property int groundPin: uart ? 1 : 4
    implicitHeight: (plug ? (uart ? 300 : 340) : 152) * picture.scale

    // Column 0 is at the right, row 0 at the top.
    function headerPlace(header, index) { // index: 0 GND, 1 VADJ, 2 to 9 channels 0 to 7
        const k = index - 2
        const top = index < 2 || (k > 0 && k % 2 === 0)
        const column = index < 2 ? index : top ? k / 2 + 1 : (k + 1) / 2 | 0
        return Qt.point(668 - header * 228 - column * pitch, boardY + (top ? 0 : pitch))
    }
    function channelPlace(c) { return headerPlace(c / 8 | 0, c % 8 + 2) }
    function plugPlace(pin) {
        if (uart) return Qt.point(422 - (pin - 1) * pitch, plugY)
        return Qt.point(569 - ((pin - 1) / 2 | 0) * pitch, plugY + (pin % 2 ? 0 : pitch))
    }

    component Pin: Rectangle {
        property point place
        property string name: ""
        property string label: ""
        property color mark: "transparent"
        readonly property bool used: name.length > 0
        x: place.x - width / 2; y: place.y - height / 2
        width: root.size; height: root.size; radius: 6
        color: used ? mark : "#14151b"
        border.color: used ? mark : Pm5.alpha(Pm5.grey, 0.6)
        Column {
            anchors.centerIn: parent
            Text {
                visible: parent.parent.used
                anchors.horizontalCenter: parent.horizontalCenter
                text: parent.parent.name; color: "#101116"; font.pixelSize: text.length > 4 ? 10 : 12; font.bold: true
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: parent.parent.label; color: parent.parent.used ? "#101116" : Pm5.dim; font.pixelSize: 10
            }
        }
    }
    component Forbidden: Pin {
        color: Pm5.alpha(Pm5.red, 0.15); border.color: Pm5.red
        Text { anchors.centerIn: parent; text: "✕"; color: Pm5.alpha(Pm5.red, 0.45); font.pixelSize: 32 }
    }
    component Wire: Shape {
        id: wire
        property point from
        property point to
        property color mark
        // Pins in the row away from the wire are reached through the gap beside them.
        readonly property bool fromGap: from.y < root.boardY + 1
        readonly property bool toGap: to.y > root.plugY + 1
        readonly property real x1: from.x - (fromGap ? root.pitch / 2 : 0)
        readonly property real x2: to.x - (toGap ? root.pitch / 2 : 0)
        readonly property real y1: root.boardY + root.pitch + root.size / 2
        readonly property real y2: root.plugY - root.size / 2
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: wire.mark; strokeWidth: 3.5; fillColor: "transparent"
            capStyle: ShapePath.RoundCap; joinStyle: ShapePath.RoundJoin
            startX: wire.from.x; startY: wire.from.y
            PathLine { x: wire.x1; y: wire.from.y }
            PathLine { x: wire.x1; y: wire.y1 }
            PathCubic {
                x: wire.x2; y: wire.y2
                control1X: wire.x1; control1Y: wire.y1 + 70
                control2X: wire.x2; control2Y: wire.y2 - 70
            }
            PathLine { x: wire.x2; y: wire.to.y }
            PathLine { x: wire.to.x; y: wire.to.y }
        }
    }

    Item {
        id: picture
        width: 756; height: 340
        transformOrigin: Item.TopLeft
        scale: Math.min(1, root.width / width)

        Rectangle { // the board, only as wide as the headers need
            x: 1; y: 1; width: 740; height: 148; radius: 16
            color: Pm5.alpha(Pm5.violet, 0.07); border.color: Pm5.alpha(Pm5.violet, 0.6); border.width: 2
            Text { x: 14; y: 10; text: "JTAGulator"; color: Pm5.violet; font.pixelSize: 15; font.bold: true }
            Rectangle {
                x: parent.width - 30; y: 58; width: 38; height: 34; radius: 4
                color: "#2a2c36"; border.color: Pm5.grey
                Text { anchors.centerIn: parent; text: "USB"; color: Pm5.dim; font.pixelSize: 11 }
            }
        }
        Rectangle { // the connector with its key
            visible: root.plug && !root.uart
            x: root.plugPlace(19).x - 32; y: root.plugY - 30
            width: 9 * root.pitch + 64; height: root.pitch + 60; radius: 6
            color: "#1b1c24"; border.color: Pm5.grey; border.width: 2
            Rectangle { x: parent.width / 2 - 21; y: 0; width: 42; height: 7; color: Pm5.grey }
        }
        Rectangle {
            visible: root.uart && root.plug
            x: root.plugPlace(3).x - 26; y: root.plugY - 26; width: 2 * root.pitch + 52; height: 52; radius: 6
            color: "#1b1c24"; border.color: Pm5.grey; border.width: 2
        }
        Text {
            visible: root.plug
            x: 0; y: root.plugY - 14; width: 150; wrapMode: Text.WordWrap
            text: root.uart ? qsTr("USB-UART-Adapter") : root.swd ? "J-Link / ST-Link" : root.husky ? "ChipWhisperer Husky" : "Olimex / J-Link"; color: Pm5.text; font.pixelSize: 15; font.bold: true
        }

        Repeater {
            model: root.signalPins
            Wire {
                required property var modelData
                visible: modelData.channel >= 0
                from: root.channelPlace(Math.max(0, modelData.channel)); to: root.plugPlace(modelData.pin); mark: modelData.color
            }
        }
        Wire { visible: root.plug; from: root.headerPlace(0, 0); to: root.plugPlace(root.groundPin); mark: root.ground }

        Repeater {
            model: 24
            Pin {
                required property int index
                readonly property var hit: root.signalPins.find(s => s.channel === index)
                place: root.channelPlace(index)
                name: hit ? hit.name : ""; label: "CH" + index; mark: hit ? hit.color : "transparent"
                opacity: hit || (index >= root.first && index <= root.last) ? 1 : 0.35
                border.color: hit ? mark : !root.plug && opacity === 1 ? Pm5.blue : Pm5.alpha(Pm5.grey, 0.6)
            }
        }
        Repeater {
            model: 3
            Item {
                id: header
                required property int index
                Pin {
                    place: root.headerPlace(header.index, 0)
                    name: header.index === 0 || !root.plug ? "GND" : ""; label: used ? "" : "GND"; mark: root.ground
                }
                Forbidden { place: root.headerPlace(header.index, 1); label: "VADJ" }
            }
        }
        Repeater {
            model: root.plug && !root.uart ? 20 : 0
            Pin {
                required property int index
                readonly property int pin: index + 1
                readonly property var hit: root.signalPins.find(s => s.pin === pin)
                visible: pin > 2 || !root.husky
                place: root.plugPlace(pin); label: pin
                name: hit ? hit.name : pin === 4 ? "GND" : pin === 1 ? "VTref" : ""
                mark: hit ? (hit.channel >= 0 ? hit.color : Pm5.grey) : pin === 4 ? root.ground : pin === 1 ? root.supply : "transparent"
            }
        }
        Repeater {
            model: root.plug && root.husky ? 2 : 0
            Forbidden { required property int index; place: root.plugPlace(index + 1); label: "3.3 V" }
        }
        Repeater {
            model: root.plug && root.uart ? ["GND", "RX", "TX"] : []
            Pin {
                required property int index
                required property string modelData
                readonly property var hit: root.signalPins.find(s => s.pin === index + 1)
                place: root.plugPlace(index + 1); name: modelData
                mark: !hit ? root.ground : hit.channel >= 0 ? hit.color : Pm5.grey
            }
        }
        Rectangle {
            visible: root.plug && !root.uart && !root.husky
            x: root.plugPlace(1).x + root.size / 2; y: root.plugY - 2; width: 44; height: 3.5; color: root.supply
        }
        Text {
            visible: root.plug && !root.uart
            x: root.husky ? 610 : 638; y: root.plugY - 10; width: 756 - x; wrapMode: Text.WordWrap
            text: root.husky ? qsTr("frei lassen, liefert selbst 3,3 V") : qsTr("vom Board, %1 V").arg(root.level)
            color: root.husky ? Pm5.red : root.supply; font.pixelSize: 12
        }
    }
}
