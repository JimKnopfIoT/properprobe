// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic

Item {
    id: page
    signal openProject()
    signal chooseFolder()
    signal searchPins(string port)
    signal updateFirmware()
    property alias frequency: freq.text

    Row {
        anchors { top: parent.top; right: parent.right; margins: 18 }
        spacing: 8
        Repeater {
            // Every language by its own name, so these are not translated.
            model: [{ code: "de", name: "Deutsch" }, { code: "en", name: "English" }]
            PmButton {
                required property var modelData
                text: modelData.name
                accent: checked ? Pm5.green : Pm5.dim
                checked: language.current === modelData.code
                onClicked: language.choose(modelData.code)
            }
        }
    }

    Column {
        anchors.centerIn: parent
        spacing: 26
        Column {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 4
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: "ProperProbe"; color: Pm5.text; font.pixelSize: 54; font.weight: Font.ExtraLight
            }
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("Pins im laufenden Betrieb beobachten, über JTAG-Boundary-Scan")
                color: Pm5.dim; font.pixelSize: 15
            }
        }
        Flow {
            id: tiles
            spacing: 14
            width: Math.min(page.width - 60, children.length > 4 ? 4 * 234 - 14 : (session.adapters.length + jtagulators.count + 3) * 234 - 14)
            Repeater {
                model: session.adapters
                Tile {
                    required property var modelData
                    glyph: "◎"
                    title: modelData.name
                    subtitle: modelData.serial ? qsTr("Seriennr. %1").arg(modelData.serial) : qsTr("verbunden")
                    accent: Pm5.green
                    enabled: !session.busy && freq.acceptableInput
                    onClicked: session.openAdapter(modelData.id, modelData.serial, Number(freq.text) * 1000)
                }
            }
            Repeater {
                id: jtagulators
                // Also without a device, to have a look at it.
                model: session.pinSearch.ports.length > 1 ? session.pinSearch.ports.slice(0, -1) : session.pinSearch.ports
                Tile {
                    required property var modelData
                    readonly property bool real: modelData.path !== "sim"
                    glyph: "◎"; title: modelData.kind === "bluetag" ? "Raspberry Pi Pico" : "JTAGulator"; accent: real ? Pm5.green : Pm5.blue
                    subtitle: real ? qsTr("Pins suchen, %1").arg(modelData.name) : qsTr("nicht angeschlossen, Simulation")
                    enabled: !session.busy
                    onClicked: page.searchPins(modelData.path)
                }
            }
            Tile {
                glyph: "◈"; title: qsTr("Demo-Board"); accent: Pm5.orange
                subtitle: qsTr("Simulation, keine Hardware nötig")
                enabled: !session.busy
                onClicked: session.openDemo()
            }
            Tile {
                glyph: "☲"; title: qsTr("Projekt öffnen"); accent: Pm5.orange
                subtitle: qsTr("Gespeicherte Zuordnung laden")
                enabled: !session.busy
                onClicked: page.openProject()
            }
            Tile {
                glyph: "⟳"; title: qsTr("Adapter suchen"); accent: Pm5.green
                subtitle: session.adapters.length ? qsTr("%1 gefunden").arg(session.adapters.length) : qsTr("Kein Adapter angeschlossen")
                enabled: !session.busy
                onClicked: { session.pinSearch.refresh(); session.refreshAdapters() }
            }
        }
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 10
            Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("TCK"); color: Pm5.dim; font.pixelSize: 13 }
            Field {
                id: freq
                width: 90; text: "1000"
                validator: IntValidator { bottom: 1; top: 30000 }
            }
            Text { anchors.verticalCenter: parent.verticalCenter; text: "kHz"; color: Pm5.dim; font.pixelSize: 13 }
            Item { width: 20; height: 1 }
            PmButton {
                accent: Pm5.blue
                text: session.bsdlFolder ? qsTr("BSDL-Ordner: %1").arg(session.bsdlFolder.split("/").pop()) : qsTr("BSDL-Ordner wählen")
                hint: qsTr("Passende Dateien werden anhand der IDCODE automatisch zugeordnet")
                onClicked: page.chooseFolder()
            }
            PmButton { accent: Pm5.blue; text: qsTr("Firmware …"); hint: qsTr("Neue Firmware für JTAGulator oder Husky"); enabled: !session.busy; onClicked: page.updateFirmware() }
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            horizontalAlignment: Text.AlignHCenter
            textFormat: Text.StyledText
            text: qsTr("BSDL-Dateien gibt es beim Chiphersteller oder auf %1.<br>Der Name muss genau zur Chipfamilie passen.")
                  .arg("<a href=\"https://bsdl.info\">bsdl.info</a>")
            color: Pm5.dim; linkColor: Pm5.blue; font.pixelSize: 12
            onLinkActivated: link => Qt.openUrlExternally(link)
            HoverHandler { cursorShape: parent.hoveredLink ? Qt.PointingHandCursor : Qt.ArrowCursor }
        }
    }
}
