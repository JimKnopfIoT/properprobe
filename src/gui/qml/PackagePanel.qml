// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import ProperProbe.Items

Card {
    id: root
    property int device: -1
    property bool all: false // every chip with a BSDL file side by side
    signal closed()
    accent: Pm5.blue
    readonly property var info: session.devices[device] || ({})
    readonly property var context: session
    readonly property var shown: {
        const l = []
        for (let i = 0; i < session.devices.length; ++i)
            if ((root.all || i === root.device) && session.devices[i].name) l.push(i)
        return l
    }
    property string hoverInfo

    Row {
        id: tools
        x: 14; y: 10; spacing: 8
        Text {
            height: 28; verticalAlignment: Text.AlignVCenter; rightPadding: 10
            text: root.all ? qsTr("Alle Chips") : (root.info.name || "") + (root.info.package ? "  ·  " + root.info.package : "")
            color: Pm5.text; font.pixelSize: 14; font.bold: true
        }
        PmButton {
            id: shape
            visible: !root.all
            implicitHeight: 28; accent: Pm5.blue
            text: qsTr("Form: ") + shapes.options[root.info.shape || 0]
            hint: qsTr("Die BSDL-Datei nennt keine Bauform, sie wird aus den Pin-Nummern geraten")
            onClicked: { shapes.current = root.info.shape; shapes.popup(shape, 0, shape.height + 4) }
        }
        PmButton {
            implicitHeight: 28; accent: Pm5.blue; checkable: true; checked: root.all
            text: qsTr("Alle Chips")
            hint: qsTr("Alle Chips der Kette nebeneinander zeigen")
            onClicked: root.all = !root.all
        }
        PmButton {
            visible: session.roles.available
            implicitHeight: 28; accent: Pm5.violet
            enabled: !session.roles.busy; checked: session.roles.on
            text: session.roles.changes > 0 ? qsTr("Pin-Funktionen · %1 Wechsel").arg(session.roles.changes) : qsTr("Pin-Funktionen")
            hint: qsTr("Liest aus dem Chip, wofür sein Programm die Pins gerade benutzt")
            onClicked: { if (session.roles.on) session.roles.stop(); else { understood.checked = false; ask.open() } }
        }
        PmButton { implicitHeight: 28; text: qsTr("Kurven"); hint: qsTr("Zurück zu den Kurven (Esc)"); onClicked: root.closed() }
    }
    Text {
        anchors { right: parent.right; rightMargin: 18; verticalCenter: tools.verticalCenter }
        visible: x > tools.x + tools.width + 10
        textFormat: Text.StyledText; font.pixelSize: 12; color: Pm5.dim
        text: "<font color='#28c76f'>●</font> " + qsTr("High") + "&nbsp; <font color='#ff8a00'>●</font> " + qsTr("High, vom Chip getrieben")
              + "&nbsp; <font color='#4db8ff'>○</font> Z&nbsp; <font color='#b58cff'>○</font> " + qsTr("in den Kurven")
    }

    GridLayout {
        id: grid
        anchors { fill: parent; topMargin: 46; bottomMargin: 36; leftMargin: 10; rightMargin: 10 }
        columns: Math.max(1, Math.ceil(Math.sqrt(root.shown.length * width / Math.max(1, height))))
        columnSpacing: 10; rowSpacing: 6
        Repeater {
            model: root.shown
            Item {
                id: chip
                required property int modelData
                readonly property var dev: session.devices[modelData] || ({})
                Layout.fillWidth: true; Layout.fillHeight: true
                Layout.preferredWidth: 100; Layout.preferredHeight: 100 // all the same size
                Text {
                    id: title
                    visible: root.all
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: chip.modelData + "  ·  " + (chip.dev.name || "") + (chip.dev.package ? "  ·  " + chip.dev.package : "")
                    color: Pm5.text; font.pixelSize: 13; font.bold: true
                }
                PackageView {
                    id: view
                    anchors { fill: parent; topMargin: root.all ? 22 : 0; bottomMargin: 20 }
                    session: root.context
                    device: root.visible ? chip.modelData : -1
                    onInfoChanged: root.hoverInfo = info
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: view.clickable ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onPositionChanged: m => view.hover(m.x, m.y)
                        onExited: view.leave()
                        onClicked: m => { view.hover(m.x, m.y); view.toggle() }
                    }
                }
                Text {
                    anchors.centerIn: view
                    visible: !view.usable
                    text: qsTr("Für dieses Gehäuse sind keine Pin-Nummern bekannt.")
                    color: Pm5.dim; font.pixelSize: 14
                }
                Text { // the instruction in the chip
                    anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom }
                    readonly property string now: chip.dev.instruction || ""
                    text: now === "EXTEST" ? qsTr("EXTEST · ProperProbe steuert die Pins") : now === "SAMPLE" ? qsTr("SAMPLE · nur beobachten")
                        : now === "BYPASS" ? qsTr("BYPASS · ausgelassen") : now
                    color: now === "EXTEST" ? Pm5.red : now === "SAMPLE" ? Pm5.green : Pm5.dim
                    font.pixelSize: 12; font.bold: true
                }
            }
        }
    }
    Text {
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 12 }
        text: root.hoverInfo || session.roles.message || qsTr("Ansicht von oben. Ein Klick auf einen Pin zeigt oder entfernt seine Kurve.")
        color: root.hoverInfo ? Pm5.text : Pm5.dim; font.pixelSize: 13
    }
    Dialog {
        id: ask
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 520; padding: 22
        background: Card { accent: Pm5.violet; color: Pm5.popup }
        contentItem: Column {
            spacing: 14
            Text { text: qsTr("Pin-Funktionen auslesen"); color: Pm5.text; font.pixelSize: 17; font.bold: true }
            Text {
                width: parent.width; wrapMode: Text.WordWrap; lineHeight: 1.25; color: Pm5.text; font.pixelSize: 13
                text: qsTr("ProperProbe liest über den Debug-Port, wie das Programm jeden Pin eingestellt hat und ob UART, SPI, I²C, Timer oder Wandler dahinter eingeschaltet sind. Der Prozessor läuft weiter, geschrieben wird nichts.")
            }
            Text {
                width: parent.width; wrapMode: Text.WordWrap; lineHeight: 1.25; color: Pm5.dim; font.pixelSize: 12
                text: qsTr("• Während der Aufzeichnung wird das wiederholt. Board aus- und einschalten zeigt, wie die Pins beim Start benutzt werden; Cursor A in den Kurven wählt den Zeitpunkt.\n• Die Aufzeichnung bekommt dadurch kurze Lücken, und sehr kurze Wechsel können fehlen.\n• Ist der Ausleseschutz (RDP) aktiv, kann schon der erste Zugriff das Programm im Gerät bis zum Aus- und Einschalten hängen lassen. Heizungen, Motoren und Ähnliches vorher abklemmen.")
            }
            RiskCheck { id: understood; width: parent.width; text: qsTr("Verstanden, das Gerät verträgt das") }
            Row {
                anchors.right: parent.right
                spacing: 8
                PmButton { text: qsTr("Abbrechen"); accent: Pm5.dim; onClicked: ask.close() }
                PmButton { text: qsTr("Auslesen"); accent: Pm5.violet; enabled: understood.checked; onClicked: { session.roles.start(); ask.close() } }
            }
        }
    }
    PmMenu {
        id: shapes
        accent: Pm5.blue
        options: [qsTr("Automatisch"), qsTr("Raster (BGA)"), qsTr("Vier Seiten (QFP)"), qsTr("PLCC"), qsTr("Zwei Reihen (SO)")]
        onPicked: choice => session.setShape(root.device, choice)
    }
}
