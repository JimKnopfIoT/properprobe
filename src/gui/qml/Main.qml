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
    DangerWindow {
        id: dangerWindow
        objectName: "danger"
        onExtest: d => { window.raise(); window.requestActivate(); extestDialog.ask(d) }
    }
    property bool searching: false // shows the page of the JTAGulator
    property bool updating: false // shows the page for the firmware of the adapters
    function openFirmware() { updating = true; firmwarePage.show() }
    function openPins(kind) { searching = true; pinSearch.demo(kind) }
    function openDanger() { dangerWindow.show() }
    function openLine(pin) { lineWindow.show(pin) }
    function openBus() { busWindow.show() }
    function openQuery() { queryWindow.show() }
    function openJtag() { jtagWindow.show() }
    // For screenshots of the first chip with a BSDL file.
    function openDialog(name) {
        const d = session.devices.findIndex(x => x.name)
        if (name === "device") deviceDialog.show(d)
        else if (name === "extest") extestDialog.ask(d)
        else if (name === "chips") { chip = d; packagePanel.all = true }
    }
    onClosing: close => {
        if (session.firmware.busy) { close.accepted = false; return } // the device would be left without firmware
        lineWindow.close(); jtagWindow.close(); queryWindow.close(); busWindow.close(); dangerWindow.close(); session.pinSearch.cancel()
    }

    StartPage {
        anchors.fill: parent
        visible: !window.connected && !window.searching && !window.updating
        onUpdateFirmware: window.openFirmware()
        onOpenProject: projectOpen.open()
        onChooseFolder: folder.open()
        onSearchPins: port => { window.searching = true; pinSearch.port = port; pinSearch.show() }
    }
    PinSearchPage {
        id: pinSearch
        anchors { fill: parent; bottomMargin: session.status ? 30 : 0 }
        visible: !window.connected && window.searching && !window.updating
        onClosed: window.searching = false
        onUpdateFirmware: window.openFirmware()
    }
    FirmwarePage {
        id: firmwarePage
        anchors.fill: parent
        visible: !window.connected && window.updating
        onClosed: { window.updating = false; session.pinSearch.refresh(); session.refreshAdapters() }
    }
    Text {
        visible: !window.connected && !window.updating
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: window.searching ? 10 : 28 }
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
            onShowDanger: window.openDanger()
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
                    onDetails: d => deviceDialog.show(d)
                    onExtest: d => extestDialog.ask(d)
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
                PackagePanel { id: packagePanel; visible: window.packageShown; device: window.chip; Layout.fillWidth: true; Layout.fillHeight: true; onClosed: window.chip = -1 }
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

    DeviceDialog { id: deviceDialog }

    // EXTEST takes the pins away from the chip: only after a warning.
    Dialog {
        id: extestDialog
        property int device: -1
        function ask(d) { device = d; understood.checked = false; open() }
        anchors.centerIn: parent
        modal: true
        width: 520
        padding: 22
        background: Card { accent: Pm5.red; color: Pm5.popup }
        contentItem: Column {
            spacing: 14
            HazardStripe { width: parent.width }
            Text {
                width: parent.width; wrapMode: Text.WordWrap
                text: qsTr("Chip %1 soll seine Pins treiben (EXTEST)").arg(extestDialog.device)
                color: Pm5.red; font.pixelSize: 17; font.bold: true
            }
            Text {
                width: parent.width; wrapMode: Text.WordWrap; lineHeight: 1.25
                color: Pm5.text; font.pixelSize: 13
                text: qsTr("Dann bestimmt ProperProbe <b>alle</b> Pins dieses Chips, nicht mehr sein Programm. Die Ausgänge behalten zuerst den Wert, den sie gerade haben; danach lassen sie sich einzeln, als Bus oder mit den sicheren Werten aus der BSDL-Datei setzen.")
            }
            Text {
                width: parent.width; wrapMode: Text.WordWrap; lineHeight: 1.25
                color: Pm5.dim; font.pixelSize: 12
                text: qsTr("• Der Chip reagiert nicht mehr auf seine Eingänge, die Schaltung bleibt im jetzigen Zustand stehen.\n• Ein Ausgang, der gegen einen anderen treibt, kann Bauteile zerstören. Vorher den Schaltplan prüfen.\n• Heizungen, Motoren, Netzteile und Ähnliches vorher abklemmen.\n• Schnelles Abtasten, Signalerkennung, I²C-Mitschnitt und Abfragen sind solange gesperrt.\n• Zurück: Beobachten wählen, Reset (F8), Trennen oder Board aus- und einschalten.")
            }
            RiskCheck { id: understood; text: qsTr("Verstanden, die Schaltung verträgt das") }
            Row {
                anchors.right: parent.right
                spacing: 8
                PmButton { text: qsTr("Abbrechen"); accent: Pm5.dim; onClicked: extestDialog.close() }
                PmButton {
                    text: qsTr("Pins übernehmen"); risky: true
                    enabled: understood.checked
                    onClicked: { session.setInstruction(extestDialog.device, "EXTEST"); extestDialog.close() }
                }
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
    Shortcut { sequence: "Ctrl+O"; enabled: !session.busy && !session.firmware.busy; onActivated: projectOpen.open() }
    // Function keys as in older boundary scan tools.
    Shortcut { sequence: "F2"; enabled: window.connected && !session.busy; onActivated: session.rescan() }
    Shortcut { sequence: "F3"; enabled: window.connected; onActivated: pins.focusSearch() }
    Shortcut { sequence: "F5"; enabled: window.connected; onActivated: session.running ? session.stop() : session.start() }
    Shortcut { sequence: "F8"; enabled: window.connected; onActivated: session.jtagReset() }
    Shortcut { sequence: "Left"; enabled: window.keys && !window.packageShown; onActivated: waves.edge(false) }
    Shortcut { sequence: "Right"; enabled: window.keys && !window.packageShown; onActivated: waves.edge(true) }
    Shortcut { sequence: "G"; enabled: window.keys && !window.packageShown; onActivated: waves.askTime() }
    Shortcut { sequence: "Ctrl+0"; enabled: window.keys && pins.selected >= 0; onActivated: session.drivePin(pins.selected, "0") }
    Shortcut { sequence: "Ctrl+1"; enabled: window.keys && pins.selected >= 0; onActivated: session.drivePin(pins.selected, "1") }
    Shortcut { sequence: "Ctrl+Z"; enabled: window.keys && pins.selected >= 0; onActivated: session.drivePin(pins.selected, "Z") }
    Shortcut { sequence: "Ctrl+T"; enabled: window.keys && pins.selected >= 0; onActivated: session.drivePin(pins.selected, "toggle") }
}
