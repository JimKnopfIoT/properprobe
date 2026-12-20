// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs

// I2C messages, also those right after the board is switched on.
Window {
    id: root
    readonly property var log: session.busLog
    readonly property bool idle: log.state === "idle"
    property var pins: []
    property int scl: -1
    property int sda: -1
    width: 900; height: 600
    minimumWidth: 640; minimumHeight: 400
    color: "#171820"
    title: qsTr("I²C-Mitschnitt") + " – ProperProbe"
    function choose() {
        pins = session.pinLabels()
        const s = session.suggestI2c()
        scl = s.scl; sda = s.sda
    }
    function show() { choose(); visible = true; raise(); requestActivate() }
    function record(atPowerOn) { log.start(scl, sda, atPowerOn, 3, session.frequency) }
    onVisibleChanged: if (!visible && !idle) log.cancel()
    Connections { target: session; function onDevicesChanged() { root.choose() } }
    Shortcut { sequence: "Escape"; onActivated: root.close() }
    FileDialog { id: target; title: qsTr("Mitschnitt speichern"); fileMode: FileDialog.SaveFile; defaultSuffix: "txt"; nameFilters: [qsTr("Text (*.txt)")]; onAccepted: root.log.save(selectedFile) }

    component PinChoice: Row {
        id: choice
        property string title
        property int pin
        signal picked(int index)
        spacing: 8
        Text { height: 34; verticalAlignment: Text.AlignVCenter; text: choice.title; color: Pm5.dim; font.pixelSize: 13 }
        PmButton {
            id: button
            enabled: root.idle && root.pins.length > 0
            accent: Pm5.blue
            text: (root.pins[choice.pin] || "?") + "  ▾"
            onClicked: menu.popup(button, 0, button.height + 4)
            PmMenu { id: menu; accent: Pm5.blue; options: root.pins; onPicked: i => choice.picked(i) }
        }
    }

    Column {
        id: top
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
        spacing: 12
        Row {
            spacing: 18
            PinChoice { title: qsTr("Takt (SCL)"); pin: root.scl; onPicked: i => root.scl = i }
            PinChoice { title: qsTr("Daten (SDA)"); pin: root.sda; onPicked: i => root.sda = i }
        }
        Row {
            spacing: 8
            PmButton { visible: root.idle; enabled: root.scl >= 0 && root.sda >= 0 && root.scl !== root.sda; text: qsTr("Beim Einschalten mitschneiden"); onClicked: root.record(true) }
            PmButton { visible: root.idle; enabled: root.scl >= 0 && root.sda >= 0 && root.scl !== root.sda; text: qsTr("Jetzt 3 s mitschneiden"); accent: Pm5.blue; onClicked: root.record(false) }
            PmButton { visible: !root.idle; text: qsTr("Abbrechen"); accent: Pm5.orange; onClicked: root.log.cancel() }
            PmButton { visible: root.idle && root.log.rows.length > 0; text: qsTr("Speichern …"); accent: Pm5.violet; onClicked: target.open() }
        }
        Text {
            width: parent.width; wrapMode: Text.WordWrap
            color: root.idle ? Pm5.blue : Pm5.orange
            font.pixelSize: root.idle ? 13 : 20
            text: root.log.state === "off" ? qsTr("1. Gerät jetzt ausschalten")
                : root.log.state === "on" ? qsTr("2. Gerät jetzt wieder einschalten")
                : root.log.state === "recording" ? qsTr("Schneidet mit …") : root.log.message
        }
    }
    ListView {
        id: list
        anchors { left: parent.left; right: parent.right; top: top.bottom; bottom: parent.bottom; margins: 16 }
        clip: true
        spacing: 8
        boundsBehavior: Flickable.StopAtBounds
        model: root.log.rows
        ScrollBar.vertical: ScrollBar {}
        delegate: Card {
            id: row
            required property var modelData
            width: list.width - 14
            height: texts.height + 20
            Column {
                id: texts
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 12; topMargin: 10 }
                spacing: 4
                Text { text: (row.modelData.time * 1000).toFixed(1) + " ms  ·  " + row.modelData.address + "  ·  " + row.modelData.action; color: Pm5.blue; font.pixelSize: 12 }
                TextEdit {
                    width: parent.width
                    readOnly: true; selectByMouse: true; wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.PlainText
                    text: row.modelData.hex; color: Pm5.text; font.family: "monospace"; font.pixelSize: 13
                }
                Text { width: parent.width; wrapMode: Text.WrapAnywhere; visible: /[^.]/.test(text); textFormat: Text.PlainText; text: row.modelData.text; color: Pm5.dim; font.family: "monospace"; font.pixelSize: 12 }
            }
        }
    }
}
