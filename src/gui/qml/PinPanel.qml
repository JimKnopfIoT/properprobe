// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic

Card {
    id: root
    signal rename(int pin, string name)
    signal bus(var pins)
    accent: Pm5.green
    property int selected: -1 // pin of the clicked row, for Ctrl+0, Ctrl+1, Ctrl+Z and Ctrl+T
    function focusSearch() { search.forceActiveFocus(); search.selectAll() }
    Connections { target: session.pins; function onModelReset() { root.selected = -1 } }

    Text {
        x: 16; y: 12
        text: qsTr("Pins"); color: Pm5.text; font.pixelSize: 14; font.bold: true
    }
    PmButton {
        anchors { right: parent.right; rightMargin: 52 }
        y: 8; implicitHeight: 24; accent: Pm5.violet
        text: qsTr("Signale erkennen"); checkable: true; checked: session.surveying
        hint: qsTr("Misst aktive Pins zwischendurch kurz im Schnelltakt\nund zeigt dahinter, ob es Takt, UART oder I²C ist.\nDie Aufzeichnung hat dabei kurze Lücken.")
        onToggled: session.surveying = checked
    }
    Text {
        anchors { right: parent.right; rightMargin: 16 }
        y: 14
        text: session.pins.count; color: Pm5.dim; font.pixelSize: 12
    }
    Field {
        id: search
        anchors { left: parent.left; right: parent.right; margins: 10 }
        y: 38
        placeholderText: qsTr("Suchen, z. B. *_OK | *RESET*")
        onTextChanged: session.pins.text = text
        Keys.onEscapePressed: { text = ""; focus = false }
    }
    Row {
        id: tools
        x: 10; y: 80; spacing: 8
        PmButton {
            implicitHeight: 26; checkable: true; text: qsTr("Nur aktive")
            hint: qsTr("Nur Pins, die sich geändert haben")
            onToggled: session.pins.activeOnly = checked
        }
        PmButton {
            implicitHeight: 26; accent: Pm5.orange; text: qsTr("Alle anzeigen")
            hint: qsTr("Alle gefilterten Pins als Kurven hinzufügen")
            onClicked: session.addWaves(session.pins.pinIndexes())
        }
        PmButton {
            implicitHeight: 26; text: qsTr("Bus …")
            enabled: session.pins.usable >= 2 && session.pins.usable <= 64
            hint: qsTr("Alle gefilterten Pins zu einem Hex-Wert zusammenfassen, 2 bis 64 Stück")
            onClicked: root.bus(session.pins.pinIndexes())
        }
    }
    ListView {
        id: list
        anchors { fill: parent; topMargin: 114; leftMargin: 6; rightMargin: 6; bottomMargin: 10 }
        clip: true
        model: session.pins
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        delegate: Rectangle {
            id: row
            required property int pin
            required property string label
            required property string port
            required property string number
            required property string type
            required property string inValue
            required property string outValue
            required property bool inWaves
            required property bool watched
            required property int device
            required property string finding
            required property bool fixed
            required property int drivable
            width: ListView.view.width; height: 34; radius: 10
            color: root.selected === row.pin ? Pm5.alpha(Pm5.green, 0.14) : mouse.containsMouse ? Qt.rgba(1, 1, 1, 0.06) : "transparent"
            MouseArea {
                id: mouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: root.selected = row.pin
                onDoubleClicked: root.rename(row.pin, row.label)
            }
            Column {
                anchors { left: parent.left; leftMargin: 10; right: chips.left; rightMargin: 6; verticalCenter: parent.verticalCenter }
                Text {
                    width: parent.width; elide: Text.ElideRight
                    textFormat: Text.PlainText
                    text: row.label; color: row.fixed ? Pm5.grey : Pm5.text; font.pixelSize: 12
                }
                Text {
                    width: parent.width; elide: Text.ElideRight
                    text: row.finding ? row.finding + "  ·  Pin " + (row.number || "?")
                                      : row.device + "  ·  Pin " + (row.number || "?") + "  ·  " + (row.label === row.port ? row.type : row.port)
                                        + (row.fixed ? "  ·  " + qsTr("ohne Zelle, nicht sichtbar") : "")
                    color: row.finding ? Pm5.violet : row.fixed ? Pm5.alpha(Pm5.grey, 0.7) : Pm5.grey; font.pixelSize: 10
                }
            }
            Row {
                id: chips
                anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                spacing: 5
                ValueChip { value: row.inValue }
                ValueChip {
                    id: out
                    value: row.outValue; output: true; drivable: row.drivable > 0
                    ToolTip.visible: outHover.hovered && row.drivable > 0; ToolTip.delay: 500; ToolTip.text: qsTr("Pin setzen")
                    HoverHandler { id: outHover; enabled: row.drivable > 0; cursorShape: Qt.PointingHandCursor }
                    TapHandler { enabled: row.drivable > 0; onTapped: { root.selected = row.pin; root.offerValues(row.pin, row.drivable, out) } }
                }
                Repeater {
                    model: row.fixed ? [] : [{ on: row.inWaves, glyph: "∿", tip: qsTr("Kurve"), c: Pm5.green },
                            { on: row.watched, glyph: "◉", tip: qsTr("Beobachten"), c: Pm5.orange }]
                    Text {
                        id: toggle
                        required property var modelData
                        required property int index
                        width: 18; horizontalAlignment: Text.AlignHCenter
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.glyph; font.pixelSize: 16; font.bold: true
                        color: modelData.on ? modelData.c : hover.hovered ? Pm5.text : Pm5.alpha(Pm5.grey, 0.6)
                        ToolTip.visible: hover.hovered; ToolTip.delay: 500; ToolTip.text: modelData.tip
                        HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
                        TapHandler { onTapped: toggle.index ? session.toggleWatch(row.pin) : session.toggleWave(row.pin) }
                    }
                }
            }
        }
    }
    function offerValues(pin, level, item) {
        values.pin = pin
        values.options = level > 1 ? ["0", "1", "Z", qsTr("Umschalten")] : ["0", "1", qsTr("Umschalten")]
        values.popup(item, 0, item.height + 4)
    }
    PmMenu {
        id: values
        property int pin: -1
        width: 150
        accent: Pm5.red
        onPicked: choice => session.drivePin(pin, ["0", "1", "Z", "toggle"][options.length === 4 ? choice : [0, 1, 3][choice]])
    }
}
