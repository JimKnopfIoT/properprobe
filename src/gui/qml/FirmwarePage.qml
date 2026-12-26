// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

// New firmware for the adapters themselves.
Item {
    id: root
    signal closed()
    readonly property var f: session.firmware
    property int chosen: 0
    readonly property var device: chosen < f.devices.length ? f.devices[chosen] : null
    readonly property bool fits: device !== null && f.fileKind === device.kind
    readonly property bool husky: device !== null && device.kind === "husky"
    readonly property bool pico: device !== null && device.kind === "pico"
    readonly property var steps: [qsTr("Probelauf im RAM"), qsTr("Löschen"), qsTr("Schreiben"), qsTr("Vergleichen"), qsTr("Neustart")]
    function show() { understood.checked = false; f.refresh() }
    onDeviceChanged: understood.checked = false

    FileDialog {
        id: choose
        title: qsTr("Firmware wählen")
        nameFilters: [qsTr("Firmware (*.eeprom *.bin *.uf2)"), qsTr("Alle Dateien (*)")]
        onAccepted: { understood.checked = false; root.f.openFile(selectedFile) }
    }

    component Heading: Text { color: Pm5.text; font.pixelSize: 15; font.bold: true }
    component Note: Text { width: parent.width; wrapMode: Text.WordWrap; color: Pm5.dim; font.pixelSize: 12; lineHeight: 1.25; linkColor: Pm5.blue; onLinkActivated: link => Qt.openUrlExternally(link) }
    component Section: Card {
        default property alias content: inner.data
        width: parent.width
        height: inner.height + 32
        Column {
            id: inner
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
            spacing: 10
        }
    }

    ColumnLayout {
        anchors { fill: parent; margins: 14 }
        spacing: 12
        Card {
            id: header
            Layout.fillWidth: true
            implicitHeight: 92
            accent: root.f.busy ? Pm5.red : root.f.done ? Pm5.green : Pm5.orange
            RowLayout {
                anchors { fill: parent; leftMargin: 18; rightMargin: 18 }
                spacing: 16
                Orb { accent: header.accent; pulsing: root.f.busy }
                Column {
                    Layout.fillWidth: true
                    spacing: 3
                    Text { text: root.f.busy ? qsTr("NICHT ABZIEHEN") : root.f.done ? qsTr("FERTIG") : "FIRMWARE"; color: header.accent; font.pixelSize: 19; font.bold: true }
                    Text { text: qsTr("Neue Firmware für JTAGulator, Husky oder Pico"); color: Pm5.text; font.pixelSize: 13; opacity: 0.85 }
                    Text {
                        visible: text.length > 0
                        color: Pm5.blue; font.pixelSize: 12
                        text: root.f.busy && root.f.step >= 0 ? root.steps[root.f.step] + "  " + Math.round(root.f.progress * 100) + " %" : ""
                    }
                }
                PmButton { enabled: !root.f.busy; accent: Pm5.dim; text: qsTr("Zurück"); onClicked: root.closed() }
            }
            Rectangle {
                visible: root.f.busy
                anchors { left: parent.left; bottom: parent.bottom; leftMargin: 18; bottomMargin: 5 }
                width: (parent.width - 36) * root.f.progress; height: 3; radius: 2; color: Pm5.red
            }
        }
        Flickable {
            Layout.fillWidth: true; Layout.fillHeight: true
            contentHeight: page.height; clip: true; boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            Column {
                id: page
                width: Math.min(parent.width, 860)
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 12
                Section {
                    visible: root.f.message.length > 0 || root.f.done
                    accent: root.f.done ? Pm5.green : Pm5.red
                    Text {
                        width: parent.width; wrapMode: Text.WordWrap; font.pixelSize: 14
                        color: root.f.done ? Pm5.green : Pm5.text
                        text: root.f.done && root.f.trial ? qsTr("Die Datei läuft. Dauerhaft geschrieben wurde nichts, nach dem nächsten Neustart läuft wieder die alte Firmware.")
                              : root.f.done ? qsTr("Die neue Firmware ist geschrieben und geprüft, das Gerät läuft wieder.") : root.f.message
                    }
                }
                Section {
                    accent: Pm5.orange
                    enabled: !root.f.busy
                    Heading { text: qsTr("1. Gerät") }
                    Flow {
                        width: parent.width; spacing: 8
                        Repeater {
                            model: root.f.devices
                            PmButton {
                                required property var modelData
                                required property int index
                                text: modelData.name + "  ·  " + modelData.info
                                checked: root.chosen === index
                                accent: checked ? Pm5.green : Pm5.dim
                                onClicked: root.chosen = index
                            }
                        }
                        PmButton { text: qsTr("Geräte neu suchen"); accent: Pm5.blue; onClicked: root.f.refresh() }
                    }
                    Note { visible: root.f.devices.length === 0; text: qsTr("Kein JTAGulator, Husky oder Pico angeschlossen. Ein Pico ohne blueTag: BOOTSEL halten und anstecken.") }
                    Note {
                        visible: root.husky && root.device.port.length > 0
                        color: Pm5.orange
                        text: qsTr("So melden sich auch andere Geräte mit einem Atmel-Chip, zum Beispiel ein Arduino Due. Nur fortfahren, wenn das wirklich der Husky ist.")
                    }
                }
                Section {
                    accent: Pm5.orange
                    enabled: !root.f.busy
                    Heading { text: qsTr("2. Datei") }
                    Text { visible: text.length > 0; width: parent.width; elide: Text.ElideMiddle; text: root.f.fileName; color: Pm5.text; font.pixelSize: 14 }
                    Text { visible: text.length > 0; width: parent.width; wrapMode: Text.WordWrap; text: root.f.fileInfo; color: root.f.fileKind ? Pm5.green : Pm5.orange; font.pixelSize: 12 }
                    Text { visible: root.f.fileKind.length > 0 && root.device !== null && !root.fits; text: qsTr("Die Datei passt nicht zum gewählten Gerät."); color: Pm5.orange; font.pixelSize: 12 }
                    PmButton { text: qsTr("Datei wählen …"); accent: Pm5.blue; onClicked: choose.open() }
                    Note {
                        textFormat: Text.StyledText
                        text: qsTr("JTAGulator: Datei JTAGulator.eeprom von %1. Husky: Datei mcufw.bin aus der ChipWhisperer-Software, Ordner hardware/firmware/cwhusky, siehe %2. Raspberry Pi Pico: Datei blueTag-….uf2 von %3.")
                              .arg("<a href=\"https://github.com/grandideastudio/jtagulator\">grandideastudio/jtagulator</a>")
                              .arg("<a href=\"https://github.com/newaetech/chipwhisperer\">newaetech/chipwhisperer</a>")
                              .arg("<a href=\"https://github.com/Aodrulez/blueTag\">Aodrulez/blueTag</a>")
                    }
                }
                Section {
                    accent: Pm5.red
                    enabled: !root.f.busy
                    HazardStripe { width: parent.width }
                    Heading { text: qsTr("3. Laden") }
                    PmButton {
                        visible: !root.husky && !root.pico
                        accent: Pm5.blue; text: qsTr("Nur im RAM testen"); enabled: root.fits
                        hint: qsTr("Zeigt, ob die Datei läuft, und schreibt nichts dauerhaft")
                        onClicked: root.f.start(root.device, true)
                    }
                    Note {
                        text: root.pico
                              ? qsTr("• Die alte Firmware wird überschrieben und lässt sich vorher nicht sichern.\n• Der Bootloader ist fest im Chip. Bricht das Schreiben ab, startet er von selbst, und der Vorgang lässt sich wiederholen.\n• Dauert wenige Sekunden. Währenddessen nicht abziehen.")
                              : root.husky
                              ? qsTr("• Der Husky löscht zuerst seine alte Firmware, sie lässt sich vorher nicht sichern.\n• Bricht es ab, bleibt er im Bootloader. Der ist fest im Chip, der Vorgang lässt sich dann wiederholen.\n• Dauert wenige Sekunden. Währenddessen nicht abziehen.")
                              : qsTr("• Die neue Firmware läuft zuerst zur Probe im RAM. Nur wenn sie dort antwortet, wird sie dauerhaft geschrieben.\n• Die alte Firmware lässt sich vorher nicht sichern.\n• Der Bootloader ist fest im Chip. Bricht das Schreiben ab, lässt es sich wiederholen.\n• Dauert etwa eine halbe Minute. Währenddessen nicht abziehen.")
                    }
                    RiskCheck { id: understood; width: parent.width; text: qsTr("Verstanden, die Firmware ersetzen"); enabled: root.fits }
                    PmButton {
                        risky: true; text: qsTr("Dauerhaft schreiben")
                        enabled: root.fits && understood.checked
                        onClicked: { understood.checked = false; root.f.start(root.device) }
                    }
                }
            }
        }
    }
}
