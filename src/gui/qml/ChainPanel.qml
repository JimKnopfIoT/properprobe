// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic

Card {
    id: root
    signal assign(int device)
    signal names(int device)
    signal show(int device)
    accent: Pm5.orange
    implicitHeight: Math.min(260, list.contentHeight + 52)
    Text {
        x: 16; y: 12
        text: qsTr("JTAG-Kette"); color: Pm5.text; font.pixelSize: 14; font.bold: true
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
            width: ListView.view.width; height: modelData.packages.length ? 68 : 56; radius: 12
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
                Text {
                    id: pack
                    readonly property bool choice: dev.modelData.packages.length > 1
                    width: Math.min(implicitWidth, parent.width); elide: Text.ElideRight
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
            }
            Row {
                id: buttons
                anchors { right: parent.right; rightMargin: 10; verticalCenter: parent.verticalCenter }
                spacing: 6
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
        id: packages
        property int device: -1
        accent: Pm5.blue
        onPicked: choice => session.setPackage(device, options[choice])
    }
}
