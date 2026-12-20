// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import ProperProbe.Items

Card {
    id: root
    property int device: -1
    signal closed()
    accent: Pm5.blue
    readonly property var info: session.devices[device] || ({})
    readonly property var context: session

    Row {
        id: tools
        x: 14; y: 10; spacing: 8
        Text {
            height: 28; verticalAlignment: Text.AlignVCenter; rightPadding: 10
            text: (root.info.name || "") + (root.info.package ? "  ·  " + root.info.package : "")
            color: Pm5.text; font.pixelSize: 14; font.bold: true
        }
        PmButton {
            id: shape
            implicitHeight: 28; accent: Pm5.blue
            text: qsTr("Form: ") + shapes.options[root.info.shape || 0]
            hint: qsTr("Die BSDL-Datei nennt keine Bauform, sie wird aus den Pin-Nummern geraten")
            onClicked: { shapes.current = root.info.shape; shapes.popup(shape, 0, shape.height + 4) }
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
    PackageView {
        id: view
        anchors { fill: parent; topMargin: 46; bottomMargin: 36; leftMargin: 10; rightMargin: 10 }
        session: root.context
        device: root.visible ? root.device : -1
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
    Text {
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 12 }
        text: view.info || (view.usable ? qsTr("Ansicht von oben. Ein Klick auf einen Pin zeigt oder entfernt seine Kurve.") : "")
        color: view.info ? Pm5.text : Pm5.dim; font.pixelSize: 13
    }
    PmMenu {
        id: shapes
        accent: Pm5.blue
        options: [qsTr("Automatisch"), qsTr("Raster (BGA)"), qsTr("Vier Seiten (QFP)"), qsTr("PLCC"), qsTr("Zwei Reihen (SO)")]
        onPicked: choice => session.setShape(root.device, choice)
    }
}
