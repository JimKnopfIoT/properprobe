// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs

// What adapter and chips say to each other.
Window {
    id: root
    property bool live: true
    property bool commands: false // one line per kind of command instead of every scan
    property var entries: []
    width: 820; height: 640
    minimumWidth: 480; minimumHeight: 320
    color: "#171820"
    title: qsTr("JTAG") + " – ProperProbe"

    function read() { entries = commands ? session.jtagTrace() : session.jtagLive() }
    onCommandsChanged: read()
    // What differs from the scan before stands out.
    function coloured(entry) {
        if (!entry.parts) return entry.tdo
        return entry.parts.map(p => p.changed ? "<b><font color='" + Pm5.orange + "'>" + p.text + "</font></b>" : p.text).join("")
    }
    function show() { visible = true; read(); raise(); requestActivate() }
    Shortcut { sequence: "Escape"; onActivated: root.close() }
    Timer { interval: 300; repeat: true; running: root.visible && root.live; onTriggered: root.read() }

    Row {
        id: tools
        x: 16; y: 14; spacing: 8
        PmButton { text: qsTr("Laufend"); checked: !root.commands; hint: qsTr("Die letzten Abfragen einzeln"); onClicked: root.commands = false }
        PmButton { text: qsTr("Befehle"); checked: root.commands; accent: Pm5.orange; hint: qsTr("Gleiche Abfragen zusammengefasst"); onClicked: root.commands = true }
        PmButton { text: root.live ? "❚❚" : "▶"; accent: Pm5.blue; hint: root.live ? qsTr("Nur die Anzeige anhalten") : qsTr("Live anzeigen"); onClicked: root.live = !root.live }
        PmButton { text: qsTr("Leeren"); accent: Pm5.orange; onClicked: { session.clearTrace(); root.read() } }
        PmButton { text: qsTr("Speichern"); accent: Pm5.blue; hint: qsTr("Die zuletzt gesendeten Befehle als Text speichern"); onClicked: saveDialog.open() }
    }
    Text {
        anchors { right: parent.right; rightMargin: 18; verticalCenter: tools.verticalCenter }
        visible: x > tools.x + tools.width + 10
        color: Pm5.blue; font.pixelSize: 12
        text: !root.live ? qsTr("Anzeige angehalten") : session.running ? qsTr("Liest laufend, %1 Abfragen/s").arg(Math.round(session.rate)) : qsTr("Aufzeichnung angehalten")
    }
    ListView {
        id: list
        anchors { fill: parent; topMargin: 62; leftMargin: 16; rightMargin: 8; bottomMargin: 10 }
        clip: true
        spacing: 10
        boundsBehavior: Flickable.StopAtBounds
        model: root.entries.length // the rows stay, so that scrolling is possible while they change
        ScrollBar.vertical: ScrollBar {}
        delegate: Item {
            id: row
            required property int index
            readonly property var entry: root.entries[index] || ({ kind: "", text: "", bits: 0, tdi: "", tdo: "", time: 0, count: 1, rate: 0 })
            readonly property color accent: entry.kind === "IR" ? Pm5.orange : entry.kind === "DR" ? Pm5.green : Pm5.red
            property bool open: false
            width: list.width - 14
            height: texts.height
            TapHandler { onTapped: row.open = !row.open }
            Rectangle {
                width: 56; height: 22; radius: 11
                color: Pm5.alpha(row.accent, 0.15); border.color: row.accent
                Text { anchors.centerIn: parent; text: row.entry.kind; color: row.accent; font.pixelSize: 11; font.bold: true }
            }
            Column {
                id: texts
                anchors { left: parent.left; leftMargin: 70; right: parent.right }
                spacing: 2
                Text {
                    width: parent.width; wrapMode: Text.WordWrap
                    visible: text.length > 0
                    text: row.entry.text
                    color: row.entry.changed === false ? Pm5.dim : Pm5.text
                    font.pixelSize: 14
                }
                Text {
                    color: Pm5.blue; font.pixelSize: 11
                    textFormat: Text.StyledText
                    text: row.entry.time.toFixed(4) + " s"
                          + (row.entry.bits > 0 ? "  ·  " + qsTr("%1 Bit").arg(row.entry.bits) : "")
                          + (row.entry.count > 1 ? "  ·  " + row.entry.count + " ×" : "")
                          + (row.entry.rate > 0 ? "  ·  " + Math.round(row.entry.rate) + " /s" : "")
                          + (row.entry.mark === "ok" ? "  ·  <font color='" + Pm5.green + "'>" + qsTr("Prüfmuster OK") + "</font>"
                             : row.entry.mark === "bad" ? "  ·  <font color='" + Pm5.red + "'>" + qsTr("Prüfmuster falsch") + "</font>" : "")
                }
                Repeater {
                    model: row.entry.bits === 0 ? [] : root.commands || row.open ? ["tdi", "tdo"] : ["tdo"]
                    Text {
                        required property string modelData
                        width: texts.width
                        textFormat: Text.StyledText
                        text: modelData === "tdi" ? "TDI → " + row.entry.tdi : "TDO ← " + root.coloured(row.entry)
                        color: Pm5.dim; font.family: "monospace"; font.pixelSize: 12
                        wrapMode: Text.WrapAnywhere
                        maximumLineCount: row.open ? 1000 : 1
                        elide: Text.ElideRight
                    }
                }
            }
        }
    }
    Text { anchors.centerIn: list; visible: list.count === 0; text: qsTr("Noch kein JTAG-Verkehr"); color: Pm5.dim; font.pixelSize: 14 }
    FileDialog {
        id: saveDialog
        title: qsTr("JTAG-Mitschnitt speichern")
        fileMode: FileDialog.SaveFile; defaultSuffix: "txt"; nameFilters: [qsTr("Text (*.txt)")]
        onAccepted: session.saveTrace(selectedFile)
    }
}
