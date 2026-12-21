// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic

// Everything known about one chip of the chain.
Dialog {
    id: root
    property var info: ({})
    function show(device) { info = session.deviceDetails(device); open() }
    anchors.centerIn: parent
    modal: true
    width: 520
    height: Math.min(parent.height - 80, content.implicitHeight + 40)
    padding: 20
    background: Card { accent: Pm5.blue; color: Pm5.popup }

    readonly property var rows: {
        const i = root.info
        if (!i.idcode) return []
        const r = [[qsTr("Position"), qsTr("%1 (0 liegt am TDO)").arg(i.index)],
                   [qsTr("IDCODE"), i.idcode]]
        if (i.part) {
            r.push([qsTr("Hersteller"), (i.maker ? i.maker + "  ·  " : "") + i.makerCode])
            r.push([qsTr("Bauteil, Version"), i.part + "  ·  " + i.version])
        }
        r.push([qsTr("IR-Länge"), String(i.irLength || "?")])
        r.push([qsTr("Befehl jetzt"), i.instruction])
        if (!i.name) return r
        r.push([qsTr("BSDL-Datei"), i.path || qsTr("eingebaut")])
        r.push([qsTr("Entity"), i.name])
        r.push([qsTr("Gehäuse"), i.package + (i.packages.length > 1 ? "  (" + i.packages.join(", ") + ")" : "")])
        r.push([qsTr("Boundary-Register"), qsTr("%1 Zellen: %2 Eingänge, %3 Ausgänge, %4 Freigaben, %5 intern")
                    .arg(i.boundaryLength).arg(i.cells.inputs).arg(i.cells.outputs).arg(i.cells.controls).arg(i.cells.inner)])
        r.push([qsTr("Pins"), qsTr("%1 sichtbar, %2 ohne Zelle").arg(i.observable).arg(i.fixed)])
        if (i.irCapture) r.push([qsTr("IR-Capture"), i.irCapture])
        r.push([qsTr("Befehle"), i.instructions.join("\n")])
        if (i.warnings.length) r.push([qsTr("Hinweise"), i.warnings.join("\n")])
        return r
    }

    contentItem: Flickable {
        clip: true
        contentHeight: content.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        Column {
            id: content
            width: parent.width
            spacing: 10
            Text {
                width: parent.width; elide: Text.ElideRight
                text: qsTr("Chip %1").arg(root.info.index) + (root.info.name ? "  ·  " + root.info.name : "")
                color: Pm5.text; font.pixelSize: 16; font.bold: true
            }
            Repeater {
                model: root.rows
                Row {
                    required property var modelData
                    width: content.width
                    spacing: 12
                    Text { width: 130; text: modelData[0]; color: Pm5.dim; font.pixelSize: 12 }
                    TextEdit {
                        width: parent.width - 142; wrapMode: Text.WrapAnywhere; readOnly: true; selectByMouse: true
                        text: modelData[1]; color: modelData[1] === "EXTEST" ? Pm5.red : Pm5.text; font.pixelSize: 12
                        selectionColor: Pm5.alpha(Pm5.blue, 0.5)
                    }
                }
            }
            Item { width: 1; height: 4 }
            PmButton { anchors.right: parent.right; text: qsTr("Schließen"); accent: Pm5.blue; onClicked: root.close() }
        }
    }
}
