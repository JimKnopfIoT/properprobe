// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import ProperProbe.Items

ApplicationWindow {
    id: window
    width: 1440; height: 880
    minimumWidth: 1080; minimumHeight: 620
    visible: true
    title: session.projectName ? session.projectName + " – ProperProbe" : "ProperProbe"
    color: "#171820"
    readonly property bool connected: session.state !== "idle"
    property int chip: -1 // whose package is shown instead of the waveforms
    readonly property bool packageShown: chip >= 0 && chip < session.devices.length
    onConnectedChanged: if (!connected) chip = -1

    SpaceBackground { anchors.fill: parent }
    LineWindow { id: lineWindow; objectName: "line" }
    BusWindow { id: busWindow; objectName: "i2c" }
    QueryWindow { id: queryWindow; objectName: "query" }
    JtagWindow { id: jtagWindow; objectName: "jtag" }
    function openLine(pin) { lineWindow.show(pin) }
    function openBus() { busWindow.show() }
    function openQuery() { queryWindow.show() }
    function openJtag() { jtagWindow.show() }
    onClosing: { lineWindow.close(); jtagWindow.close(); queryWindow.close(); busWindow.close() }

    StartPage {
        anchors.fill: parent
        visible: !window.connected
        onOpenProject: projectOpen.open()
        onChooseFolder: folder.open()
    }
    Text {
        visible: !window.connected
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 28 }
        text: session.status; color: Pm5.blue; font.pixelSize: 14
    }

    ColumnLayout {
        anchors { fill: parent; margins: 14 }
        visible: window.connected
        spacing: 12
        Header {
            Layout.fillWidth: true
            onSaveProject: projectSave.open()
            onExportVcd: vcd.open()
            onShowJtag: window.openJtag()
            onShowQueries: window.openQuery()
            onShowBus: window.openBus()
        }
        RowLayout {
            spacing: 12
            ColumnLayout {
                Layout.preferredWidth: 310
                Layout.maximumWidth: 310
                spacing: 12
                ChainPanel {
                    Layout.fillWidth: true
                    onAssign: d => { bsdl.device = d; bsdl.open() }
                    onNames: d => { names.device = d; names.open() }
                    onShow: d => window.chip = window.chip === d ? -1 : d
                }
                PinPanel {
                    id: pins
                    Layout.fillWidth: true; Layout.fillHeight: true
                    onRename: (pin, name) => { renamer.pin = pin; nameField.text = name; renamer.open() }
                    onBus: p => busDialog.start(p)
                }
            }
            ColumnLayout {
                spacing: 12
                WatchPanel { Layout.fillWidth: true }
                WavePanel { id: waves; onOpenLine: p => window.openLine(p); visible: !window.packageShown; Layout.fillWidth: true; Layout.fillHeight: true }
                PackagePanel { visible: window.packageShown; device: window.chip; Layout.fillWidth: true; Layout.fillHeight: true; onClosed: window.chip = -1 }
            }
        }
    }

    Dialog {
        id: renamer
        property int pin: -1
        anchors.centerIn: parent
        modal: true
        width: 340
        padding: 20
        background: Card { accent: Pm5.green; color: Pm5.popup }
        onOpened: { nameField.forceActiveFocus(); nameField.selectAll() }
        function apply() { session.rename(pin, nameField.text); close() }
        contentItem: Column {
            spacing: 14
            Text { text: qsTr("Pin benennen"); color: Pm5.text; font.pixelSize: 16; font.bold: true }
            Field { id: nameField; width: parent.width; placeholderText: qsTr("Leer = Name aus der BSDL-Datei"); onAccepted: renamer.apply() }
            Row {
                anchors.right: parent.right
                spacing: 8
                PmButton { text: qsTr("Abbrechen"); accent: Pm5.dim; onClicked: renamer.close() }
                PmButton { text: qsTr("Übernehmen"); onClicked: renamer.apply() }
            }
        }
    }

    Dialog {
        id: busDialog
        property var members: []
        property bool output: false
        anchors.centerIn: parent
        modal: true
        width: 400
        padding: 20
        background: Card { accent: Pm5.green; color: Pm5.popup }
        function start(pins) {
            const s = session.suggestBus(pins)
            members = s.pins; output = s.output; busName.text = s.name
            open()
        }
        function apply() { if (session.addBus(busName.text, members, output)) close() }
        onOpened: { busName.forceActiveFocus(); busName.selectAll() }
        contentItem: Column {
            spacing: 14
            Text { text: qsTr("Bus aus %1 Pins").arg(busDialog.members.length); color: Pm5.text; font.pixelSize: 16; font.bold: true }
            Field { id: busName; width: parent.width; placeholderText: qsTr("Name"); onAccepted: busDialog.apply() }
            Text {
                width: parent.width; wrapMode: Text.WordWrap; maximumLineCount: 5; elide: Text.ElideRight
                text: qsTr("Höchstes Bit zuerst: ") + session.labels(busDialog.members).join(", ")
                color: Pm5.dim; font.pixelSize: 12; lineHeight: 1.2
            }
            Row {
                spacing: 8
                PmButton { implicitHeight: 28; text: qsTr("Umkehren"); hint: qsTr("Reihenfolge der Bits umkehren"); onClicked: busDialog.members = busDialog.members.slice().reverse() }
                PmButton {
                    implicitHeight: 28
                    accent: busDialog.output ? Pm5.orange : Pm5.green
                    text: busDialog.output ? qsTr("Ausgangstreiber") : qsTr("Pegel am Pin")
                    hint: qsTr("Was angezeigt wird, wenn ein Pin beides hat")
                    onClicked: busDialog.output = !busDialog.output
                }
            }
            Row {
                anchors.right: parent.right
                spacing: 8
                PmButton { text: qsTr("Abbrechen"); accent: Pm5.dim; onClicked: busDialog.close() }
                PmButton { text: qsTr("Hinzufügen"); onClicked: busDialog.apply() }
            }
        }
    }

    FileDialog { id: projectOpen; title: qsTr("Projekt öffnen"); nameFilters: [qsTr("Projekte (*.pprobe)")]; onAccepted: session.loadProject(selectedFile) }
    FileDialog { id: projectSave; title: qsTr("Projekt speichern"); fileMode: FileDialog.SaveFile; defaultSuffix: "pprobe"; nameFilters: [qsTr("Projekte (*.pprobe)")]; onAccepted: session.saveProject(selectedFile) }
    FileDialog { id: vcd; title: qsTr("Aufzeichnung exportieren"); fileMode: FileDialog.SaveFile; defaultSuffix: "vcd"; nameFilters: ["Value Change Dump (*.vcd)"]; onAccepted: session.exportVcd(selectedFile) }
    FileDialog { id: bsdl; property int device: 0; title: qsTr("BSDL-Datei wählen"); nameFilters: [qsTr("BSDL-Dateien (*.bsd *.bsdl *.bsm)"), qsTr("Alle Dateien (*)")]; onAccepted: session.assignBsdl(device, selectedFile) }
    FileDialog { id: names; property int device: 0; title: qsTr("Datei mit Pin-Zuordnungen wählen"); nameFilters: [qsTr("Pin-Zuordnungen (*.qsf *.ucf *.xdc)")]; onAccepted: session.importNames(device, selectedFile) }
    FolderDialog { id: folder; title: qsTr("Ordner mit BSDL-Dateien"); onAccepted: session.setBsdlFolder(selectedFolder) }

    readonly property bool keys: connected && !(activeFocusItem instanceof TextInput)
    Shortcut { sequence: "Space"; enabled: window.keys; onActivated: session.running ? session.stop() : session.start() }
    Shortcut { sequence: "F"; enabled: window.keys; onActivated: waves.fit() }
    Shortcut { sequence: "T"; enabled: window.keys; onActivated: waves.trigger() }
    Shortcut { sequence: "L"; enabled: window.keys; onActivated: waves.live() }
    Shortcut { sequence: "+"; enabled: window.keys; onActivated: waves.zoom(1 / 1.5) }
    Shortcut { sequence: "-"; enabled: window.keys; onActivated: waves.zoom(1.5) }
    Shortcut { sequence: "Escape"; enabled: window.keys; onActivated: if (window.packageShown) window.chip = -1; else waves.resetCursors() }
    Shortcut { sequence: "Ctrl+F"; enabled: window.connected; onActivated: pins.focusSearch() }
    Shortcut { sequence: "Ctrl+S"; enabled: window.connected; onActivated: projectSave.open() }
    Shortcut { sequence: "Ctrl+O"; enabled: !session.busy; onActivated: projectOpen.open() }
}
