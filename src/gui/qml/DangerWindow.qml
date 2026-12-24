// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs

// The red section: everything that changes the connected device.
Window {
    id: root
    signal extest(int device) // asks first
    readonly property var d: session.danger
    width: 760; height: 780
    minimumWidth: 620; minimumHeight: 480
    color: "#1f1518"
    title: qsTr("Eingriffe") + " – ProperProbe"
    function show() { visible = true; raise(); requestActivate() }
    Shortcut { sequence: "Escape"; onActivated: root.close() }
    FileDialog {
        id: program
        title: qsTr("Programm für das RAM wählen")
        nameFilters: [qsTr("Programme (*.elf *.axf *.hex *.bin)"), qsTr("Alle Dateien (*)")]
        onAccepted: root.d.openFile(selectedFile)
    }

    component Heading: Text { color: Pm5.text; font.pixelSize: 15; font.bold: true }
    component Note: Text { width: parent.width; wrapMode: Text.WordWrap; color: Pm5.dim; font.pixelSize: 12; lineHeight: 1.2 }
    component Section: Card {
        default property alias content: inner.data
        width: parent.width
        height: inner.height + 32
        accent: Pm5.red
        Column {
            id: inner
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
            spacing: 10
        }
    }

    HazardStripe { id: stripe; width: parent.width; height: 10 }
    Flickable {
        anchors { left: parent.left; right: parent.right; top: stripe.bottom; bottom: parent.bottom }
        contentHeight: page.height + 32
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        Column {
            id: page
            x: 16; y: 16
            width: parent.width - 32
            spacing: 12
            Section {
                Text { text: qsTr("Roter Bereich"); color: Pm5.red; font.pixelSize: 20; font.bold: true }
                Note {
                    color: Pm5.text; font.pixelSize: 13
                    text: qsTr("Alles hier greift in das laufende Gerät ein. Steht sein Programm, regelt niemand mehr Temperatur, Drehzahl oder Spannung. <b>Heizungen, Motoren, Netzteile und Ähnliches vorher abklemmen.</b>")
                }
                Note { text: qsTr("Bei einem STM32F1 mit aktivem Ausleseschutz (RDP) kann schon der erste Zugriff, also auch das Freigeben, sein Programm bis zum Aus- und Einschalten hängen lassen.") }
                Note { text: qsTr("Rot gefüllte Knöpfe mit Warnzeichen verändern etwas am Gerät. In den Flash schreibt ProperProbe nicht.") }
                RiskCheck {
                    text: qsTr("Verstanden, Eingriffe bis zum Trennen freigeben")
                    checked: root.d.unlocked
                    enabled: !root.d.active
                    onToggled: { root.d.unlocked = checked; checked = Qt.binding(() => root.d.unlocked) }
                }
            }
            Text { visible: text.length > 0; width: parent.width; wrapMode: Text.WordWrap; text: root.d.message; color: Pm5.blue; font.pixelSize: 13 }

            Section {
                Heading { text: qsTr("Prozessor") }
                Note { visible: !root.d.available; text: qsTr("Geht nur mit einem STM32F1, dem seine BSDL-Datei zugeordnet ist.") }
                Text {
                    visible: root.d.available
                    text: root.d.stateName
                    color: root.d.active ? Pm5.red : root.d.state === "off" ? Pm5.green : Pm5.dim; font.pixelSize: 18
                }
                Flow {
                    width: parent.width; spacing: 8
                    enabled: root.d.available && root.d.unlocked && !root.d.busy
                    PmButton { risky: true; text: qsTr("Anhalten"); enabled: !root.d.active || root.d.state === "ram"; hint: qsTr("Ausgänge bleiben, wie sie gerade sind"); onClicked: root.d.halt() }
                    PmButton { risky: true; text: qsTr("Weiterlaufen"); enabled: root.d.state === "halted" || root.d.state === "ramHalted"; onClicked: root.d.resume() }
                    PmButton { risky: true; text: qsTr("Reset, zurück zum Original"); hint: qsTr("Startet das Programm im Flash neu"); onClicked: root.d.restart() }
                }
                Grid {
                    visible: root.d.registers.length > 0
                    columns: 4; columnSpacing: 22; rowSpacing: 4
                    Repeater {
                        model: root.d.registers
                        Text { required property var modelData; text: modelData[0].padEnd(5) + modelData[1]; color: Pm5.text; font.family: "monospace"; font.pixelSize: 12 }
                    }
                }
                Note { text: qsTr("Beim Trennen läuft ein angehaltener Prozessor weiter. Zieht man den Adapter einfach ab, bleibt er stehen, bis das Gerät aus- und eingeschaltet wird.") }
            }

            Section {
                Heading { text: qsTr("Programm ins RAM laden") }
                Note { text: qsTr("Der Chip wird zurückgesetzt und startet dann das gewählte Programm. Der Flash bleibt unberührt, solange dieses Programm nicht selbst hineinschreibt. Nach einem Reset oder dem Einschalten läuft wieder das Original.") }
                Text {
                    visible: root.d.fileName.length > 0
                    width: parent.width; elide: Text.ElideMiddle
                    text: root.d.fileName; color: Pm5.text; font.pixelSize: 14
                }
                Text {
                    visible: text.length > 0
                    width: parent.width; wrapMode: Text.WordWrap
                    text: root.d.fileInfo; color: root.d.fileUsable ? Pm5.green : Pm5.orange; font.pixelSize: 12
                }
                Row {
                    spacing: 8
                    PmButton { text: qsTr("Datei wählen …"); accent: Pm5.blue; enabled: !root.d.busy; onClicked: program.open() }
                    PmButton {
                        risky: true; text: qsTr("Laden und starten")
                        enabled: root.d.available && root.d.unlocked && root.d.fileUsable && !root.d.busy
                        onClicked: root.d.runFile()
                    }
                    Text { height: 34; verticalAlignment: Text.AlignVCenter; visible: root.d.busy && root.d.progress > 0; text: Math.round(root.d.progress * 100) + " %"; color: Pm5.orange; font.pixelSize: 13 }
                }
            }

            Section {
                Heading { text: qsTr("Pins treiben (EXTEST)") }
                Note { text: qsTr("ProperProbe bestimmt dann alle Pins eines Chips, nicht mehr sein Programm. Vorher kommt noch eine Abfrage.") }
                Flow {
                    width: parent.width; spacing: 8
                    enabled: root.d.unlocked && !root.d.active && !session.busy
                    Repeater {
                        model: session.devices
                        PmButton {
                            required property var modelData
                            required property int index
                            visible: modelData.name.length > 0
                            risky: true
                            enabled: modelData.instruction !== "EXTEST"
                            text: index + " · " + modelData.name
                            onClicked: root.extest(index)
                        }
                    }
                }
            }
        }
    }
}
