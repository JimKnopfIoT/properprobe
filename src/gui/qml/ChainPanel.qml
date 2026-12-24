// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic

Card {
    id: root
    signal assign(int device)
    signal names(int device)
    signal show(int device)
    signal details(int device)
    signal extest(int device) // asks first
    accent: Pm5.orange
    implicitHeight: Math.min(260, list.contentHeight + 52)
    Text {
        x: 16; y: 12
        text: qsTr("JTAG-Kette"); color: Pm5.text; font.pixelSize: 14; font.bold: true
    }
    Row {
        anchors { right: parent.right; rightMargin: 10 }
        y: 7; spacing: 6
        PmButton {
            implicitHeight: 24; accent: Pm5.orange; text: qsTr("Neu einlesen")
            hint: qsTr("Kette neu erkennen, Namen und Kurven bleiben (F2)")
            enabled: !session.busy
            onClicked: session.rescan()
        }
        PmButton {
            implicitHeight: 24; accent: Pm5.orange; text: qsTr("Reset")
            hint: qsTr("JTAG-Reset: alle Chips arbeiten wieder selbst,\ngetriebene Pins werden freigegeben (F8)")
            enabled: !session.busy
            onClicked: session.jtagReset()
        }
    }
    ListView {
        id: list
        anchors { fill: parent; topMargin: 38; leftMargin: 10; rightMargin: 10; bottomMargin: 10 }
        clip: true
        spacing: 6
        model: session.devices
        delegate: Rectangle {
            id: dev
            required property var modelData
            required property int index
            readonly property color accent: modelData.warning ? Pm5.red : modelData.name ? Pm5.green : modelData.debugPort ? Pm5.dim : Pm5.orange
            width: ListView.view.width; height: modelData.name ? 68 : 56; radius: 12
            color: Pm5.alpha(accent, 0.07)
            border.color: Pm5.alpha(accent, 0.4)
            Column {
                anchors { left: parent.left; right: buttons.left; margins: 12; verticalCenter: parent.verticalCenter }
                spacing: 2
                Text {
                    width: parent.width; elide: Text.ElideRight
                    text: dev.index + "  ·  " + (dev.modelData.name || (dev.modelData.debugPort ? qsTr("ARM-Debug-Anschluss") : dev.modelData.maker || qsTr("Unbekannter Chip")))
                    color: Pm5.text; font.pixelSize: 13; font.bold: true
                }
                Text {
                    width: parent.width; elide: Text.ElideRight
                    text: dev.modelData.warning || (dev.modelData.idcode + "  ·  IR " + (dev.modelData.irLength || "?"))
                    color: dev.modelData.warning ? Pm5.red : Pm5.dim; font.pixelSize: 11
                }
                Row {
                    width: parent.width
                    spacing: 10
                    visible: dev.modelData.name.length > 0
                    Text {
                        id: pack
                        readonly property bool choice: dev.modelData.packages.length > 1
                        width: Math.min(implicitWidth, parent.width - mode.width - 10); elide: Text.ElideRight
                        visible: dev.modelData.packages.length > 0
                        text: (dev.modelData.package || qsTr("Gehäuse wählen")) + (choice ? "  ▾" : "")
                        color: !dev.modelData.package ? Pm5.orange : choice ? Pm5.blue : Pm5.dim; font.pixelSize: 11
                        ToolTip.visible: packHover.hovered && choice; ToolTip.delay: 500; ToolTip.text: qsTr("Gehäuse")
                        HoverHandler { id: packHover; cursorShape: pack.choice ? Qt.PointingHandCursor : Qt.ArrowCursor }
                        TapHandler {
                            enabled: pack.choice
                            onTapped: {
                                packages.device = dev.index
                                packages.options = dev.modelData.packages
                                packages.current = dev.modelData.packages.indexOf(dev.modelData.package)
                                packages.popup(pack, 0, pack.height + 4)
                            }
                        }
                    }
                    Text {
                        id: mode
                        readonly property string now: dev.modelData.instruction
                        readonly property bool choice: dev.modelData.name.length > 0
                        text: now + (choice ? " ▾" : "")
                        color: now === "EXTEST" ? Pm5.red : now === "SAMPLE" ? Pm5.green : Pm5.dim
                        font.pixelSize: 11; font.bold: now === "EXTEST"
                        ToolTip.visible: modeHover.hovered && choice; ToolTip.delay: 500; ToolTip.text: qsTr("Befehl im Chip")
                        HoverHandler { id: modeHover; cursorShape: mode.choice ? Qt.PointingHandCursor : Qt.ArrowCursor }
                        TapHandler {
                            enabled: mode.choice && !session.busy
                            onTapped: {
                                modes.device = dev.index
                                modes.driving = mode.now === "EXTEST"
                                modes.current = ["SAMPLE", "EXTEST", "BYPASS"].indexOf(mode.now)
                                modes.popup(mode, 0, mode.height + 4)
                            }
                        }
                    }
                }
            }
            Row {
                id: buttons
                anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                spacing: 6
                PmButton {
                    implicitHeight: 28; implicitWidth: 28; leftPadding: 0; rightPadding: 0
                    text: "i"; accent: Pm5.blue
                    hint: qsTr("Eigenschaften des Chips")
                    onClicked: root.details(dev.index)
                }
                PmButton {
                    implicitHeight: 28; implicitWidth: 34; leftPadding: 0; rightPadding: 0
                    text: "▦"; accent: Pm5.blue
                    hint: qsTr("Gehäuse mit den Pegeln aller Pins zeigen")
                    visible: dev.modelData.name.length > 0
                    onClicked: root.show(dev.index)
                }
                PmButton {
                    implicitHeight: 28; implicitWidth: 34; leftPadding: 0; rightPadding: 0
                    text: "Aa"; accent: Pm5.blue
                    hint: qsTr("Pin-Namen aus .qsf, .ucf oder .xdc übernehmen")
                    visible: dev.modelData.name.length > 0
                    onClicked: root.names(dev.index)
                }
                PmButton {
                    implicitHeight: 28
                    text: "BSDL"; accent: dev.accent
                    hint: session.running ? qsTr("Zum Wechseln der BSDL-Datei zuerst anhalten")
                                          : dev.modelData.file || qsTr("BSDL-Datei zuordnen")
                    visible: !session.demo && !dev.modelData.debugPort
                    opacity: session.running ? 0.4 : 1 // still shows the hint
                    onClicked: if (!session.running) root.assign(dev.index)
                }
            }
        }
    }
    PmMenu {
        id: modes
        property int device: -1
        property bool driving: false
        width: 260
        accent: driving ? Pm5.red : Pm5.green
        options: [qsTr("Beobachten (SAMPLE)"), qsTr("Pins treiben (EXTEST) …"), qsTr("Auslassen (BYPASS)")]
                 .concat(driving ? [qsTr("Alle auf sichere Werte (BSDL)"), qsTr("Alle Ausgänge hochohmig (Z)")] : [])
        onPicked: choice => {
            if (choice === 1 && !driving) root.extest(device)
            else if (choice === 0 || choice === 2) session.setInstruction(device, choice ? "BYPASS" : "SAMPLE")
            else if (choice === 3) session.driveSafe(device)
            else if (choice === 4) session.driveAllZ(device)
        }
    }
    PmMenu {
        id: packages
        property int device: -1
        accent: Pm5.blue
        onPicked: choice => session.setPackage(device, options[choice])
    }
}
