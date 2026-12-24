// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts

Card {
    id: root
    signal saveProject()
    signal exportVcd()
    signal showJtag()
    signal showQueries()
    signal showBus()
    signal showDanger()
    readonly property bool narrow: width < 1560 // keeps room for the status line
    readonly property bool lost: session.state === "lost"
    accent: lost ? Pm5.red : session.running ? Pm5.green : Pm5.orange
    implicitHeight: 92

    RowLayout {
        anchors { fill: parent; leftMargin: 18; rightMargin: 18 }
        spacing: root.narrow ? 9 : 16
        Orb { accent: root.accent; pulsing: session.running && !root.lost }
        Column {
            Layout.fillWidth: true
            spacing: 3
            Text {
                text: root.lost ? qsTr("KEINE VERBINDUNG ZUM BOARD") : session.running ? "CONNECTED" : "READY"
                color: root.accent; font.pixelSize: 19; font.bold: true
            }
            Text {
                width: parent.width; elide: Text.ElideRight
                text: session.adapterName + (session.projectName ? "  ·  " + session.projectName : "")
                color: Pm5.text; font.pixelSize: 13; opacity: 0.85
            }
            Text {
                width: parent.width; elide: Text.ElideRight
                text: session.status; color: Pm5.blue; font.pixelSize: 12
            }
        }
        Repeater {
            model: [{ v: session.rate.toFixed(0), u: qsTr("Bilder/s") },
                    { v: (session.endTime - session.beginTime).toFixed(1), u: qsTr("Sekunden") }]
            Column {
                required property var modelData
                visible: root.width > 1250
                Layout.preferredWidth: root.narrow ? 72 : 96
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: modelData.v; color: Pm5.text; font.pixelSize: root.narrow ? 28 : 34; font.weight: Font.ExtraLight
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: modelData.u; color: Pm5.dim; font.pixelSize: 11
                }
            }
        }
        PmButton {
            text: session.running ? qsTr("❚❚  Anhalten") : qsTr("▶  Aufzeichnen")
            accent: session.running ? Pm5.orange : Pm5.green
            hint: qsTr("Leertaste")
            onClicked: session.running ? session.stop() : session.start()
        }
        PmButton { text: qsTr("JTAG"); accent: Pm5.violet; hint: qsTr("Zeigt den Verkehr zwischen Adapter und Chip"); onClicked: root.showJtag() }
        PmButton { text: "I²C"; accent: Pm5.violet; hint: qsTr("I²C-Daten mitschneiden, auch direkt beim Einschalten"); onClicked: root.showBus() }
        PmButton { text: qsTr("Abfragen"); accent: Pm5.violet; hint: qsTr("Ausleseschutz, Speicherkarte und Speicherabzug"); onClicked: root.showQueries() }
        PmButton { text: qsTr("Löschen"); accent: Pm5.orange; hint: qsTr("Aufzeichnung verwerfen"); onClicked: session.clear() }
        PmButton { text: root.narrow ? qsTr("Export") : qsTr("Aufnahme exportieren"); accent: Pm5.blue; hint: qsTr("Speichert die aufgezeichneten Kurven als VCD-Datei,\nz. B. zum Ansehen in GTKWave"); onClicked: root.exportVcd() }
        PmButton { text: root.narrow ? qsTr("Projekt") : qsTr("Projekt speichern"); accent: Pm5.blue; hint: qsTr("Speichert Adapter, BSDL-Dateien, Namen und Auswahl der Pins,\naber nicht die Aufnahme (Strg+S)"); onClicked: root.saveProject() }
        PmButton { text: qsTr("Trennen"); accent: Pm5.dim; onClicked: session.closeAdapter() }
        Rectangle { Layout.preferredWidth: 1; Layout.preferredHeight: 40; color: Pm5.alpha(Pm5.red, 0.5) }
        PmButton {
            risky: true
            checked: session.danger.active
            text: session.danger.active ? session.danger.stateName : qsTr("Eingriffe")
            hint: qsTr("Roter Bereich: alles, was das Gerät verändert,\nz. B. Prozessor anhalten oder ein Programm ins RAM laden")
            onClicked: root.showDanger()
        }
    }
}
