// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs

// Read protection, memory map and memory contents of the chip.
Window {
    id: root
    readonly property var q: session.queries
    property bool asking: false
    property int wanted: -1 // region to read after the warning, -1: only check
    width: 860; height: 760
    minimumWidth: 620; minimumHeight: 480
    color: "#171820"
    title: qsTr("Abfragen") + " – ProperProbe"
    function show() { visible = true; raise(); requestActivate() }
    function size(n) { return n === 0 ? "" : n < 1024 ? qsTr("%1 Byte").arg(n) : (n / 1024) + " KB" }
    Shortcut { sequence: "Escape"; onActivated: root.close() }
    FileDialog { id: target; title: qsTr("Abzug speichern"); fileMode: FileDialog.SaveFile; defaultSuffix: "bin"; nameFilters: [qsTr("Binärdatei (*.bin)")]; onAccepted: root.q.save(selectedFile) }

    Column {
        id: content
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
        spacing: 12
        Card {
            width: parent.width
            height: head.height + 32
            accent: root.asking ? Pm5.orange : root.q.protection === "on" ? Pm5.red : root.q.protection === "off" ? Pm5.green : Pm5.grey
            Column {
                id: head
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
                spacing: 10
                Text {
                    width: parent.width; wrapMode: Text.WordWrap
                    color: root.asking ? Pm5.orange : root.q.protection === "on" ? Pm5.red : root.q.protection === "off" ? Pm5.green : Pm5.text
                    font.pixelSize: 20
                    text: root.asking ? qsTr("Das Gerät könnte dabei stehen bleiben")
                        : root.q.protection === "on" ? qsTr("Ausleseschutz (RDP) ist aktiv")
                        : root.q.protection === "off" ? qsTr("Ausleseschutz (RDP) ist aus") : qsTr("Ausleseschutz (RDP) unbekannt")
                }
                Text {
                    width: parent.width; wrapMode: Text.WordWrap
                    visible: text.length > 0
                    color: Pm5.dim; font.pixelSize: 13; lineHeight: 1.2
                    text: root.asking ? qsTr("Die Abfrage schaltet den Debug-Anschluss des Chips ein. Ist der Ausleseschutz aktiv, sperrt der Chip dann Teile seines Flash, auch für das eigene Programm. Es kann bis zum Aus- und Einschalten hängen, und Ausgänge bleiben, wie sie gerade sind. Heizungen, Motoren und Ähnliches deshalb vorher abklemmen.")
                        : !root.q.available ? qsTr("Geht nur mit einem STM32F1, dem seine BSDL-Datei zugeordnet ist.")
                        : root.q.protection === "on" ? qsTr("Das Programm im Flash lässt sich nicht auslesen. Falls das Gerät jetzt hängt, einmal aus- und einschalten.")
                        : root.q.protection === "off" ? "" : qsTr("Liest nur Register, schreibt nichts in den Speicher und hält den Prozessor nicht an.")
                }
                Row {
                    spacing: 8
                    PmButton { visible: !root.asking; text: qsTr("Ausleseschutz prüfen"); enabled: root.q.available && !root.q.busy; onClicked: { root.wanted = -1; root.asking = true } }
                    PmButton { visible: root.asking; text: root.wanted < 0 ? qsTr("Trotzdem prüfen") : qsTr("Trotzdem lesen"); accent: Pm5.orange; onClicked: { root.asking = false; if (root.wanted < 0) root.q.check(); else root.q.dump(root.wanted) } }
                    PmButton { visible: root.asking; text: qsTr("Abbrechen"); accent: Pm5.dim; onClicked: root.asking = false }
                }
                Text { visible: text.length > 0; width: parent.width; wrapMode: Text.WordWrap; text: root.q.message; color: Pm5.blue; font.pixelSize: 12 }
                Repeater {
                    model: root.q.facts
                    Text { required property var modelData; text: modelData[0] + ":  " + modelData[1]; color: Pm5.dim; font.pixelSize: 12 }
                }
            }
        }
        Text { visible: root.q.regions.length > 0; text: qsTr("Speicherkarte"); color: Pm5.text; font.pixelSize: 14; font.bold: true }
        Repeater {
            model: root.q.regions
            Rectangle {
                id: region
                objectName: "region"
                required property var modelData
                required property int index
                readonly property color accent: !modelData.known ? Pm5.grey : modelData.readable ? Pm5.green : modelData.size > 0 ? Pm5.red : Pm5.grey
                width: content.width; height: 34; radius: 10
                color: Pm5.alpha(accent, 0.07); border.color: Pm5.alpha(accent, 0.4)
                Text { x: 12; anchors.verticalCenter: parent.verticalCenter; text: region.modelData.start; color: Pm5.blue; font.family: "monospace"; font.pixelSize: 12 }
                Text { x: 110; anchors.verticalCenter: parent.verticalCenter; text: region.modelData.name; color: Pm5.text; font.pixelSize: 13 }
                Text { x: 320; anchors.verticalCenter: parent.verticalCenter; text: root.size(region.modelData.size); color: Pm5.text; font.pixelSize: 12 }
                Text { x: 390; width: read.x - x - 8; elide: Text.ElideRight; anchors.verticalCenter: parent.verticalCenter; text: region.modelData.note; color: Pm5.dim; font.pixelSize: 11 }
                PmButton {
                    id: read
                    anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
                    implicitHeight: 26; text: qsTr("Abzug")
                    opacity: region.modelData.readable ? (enabled ? 1 : 0.35) : 0
                    enabled: region.modelData.readable && !root.q.busy && !root.asking
                    onClicked: {
                        if (region.modelData.known) {
                            root.q.dump(region.index)
                        } else { // the first access to the chip
                            root.wanted = region.index
                            root.asking = true
                        }
                    }
                }
            }
        }
        Row {
            visible: root.q.dumpName.length > 0
            spacing: 10
            Text { height: 28; verticalAlignment: Text.AlignVCenter; text: root.q.dumpName; color: Pm5.text; font.pixelSize: 14; font.bold: true }
            Text { height: 28; verticalAlignment: Text.AlignVCenter; visible: root.q.busy; text: Math.round(root.q.progress * 100) + " %"; color: Pm5.orange; font.pixelSize: 13 }
            PmButton { implicitHeight: 28; visible: root.q.busy; text: qsTr("Abbrechen"); accent: Pm5.orange; onClicked: root.q.cancel() }
            PmButton { implicitHeight: 28; visible: !root.q.busy && root.q.dumpRows > 0; text: qsTr("Speichern …"); accent: Pm5.blue; onClicked: target.open() }
        }
    }
    ListView {
        anchors { left: parent.left; right: parent.right; top: content.bottom; bottom: parent.bottom; margins: 16; topMargin: 8 }
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: root.q.dumpRows
        ScrollBar.vertical: ScrollBar {}
        delegate: Text { required property int index; text: root.q.row(index); textFormat: Text.PlainText; color: Pm5.text; font.family: "monospace"; font.pixelSize: 13 }
    }
}
