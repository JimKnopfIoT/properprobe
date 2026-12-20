// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic
import ProperProbe.Items

Card {
    id: root
    accent: Pm5.green
    readonly property int nameWidth: 236
    readonly property int axis: 34
    signal openLine(int pin)
    function fit() { view.fit() }
    function zoom(f) { view.zoom(f, view.width / 2) }
    function resetCursors() { view.clearCursors() }

    function duration(s) {
        const a = Math.abs(s)
        return a < 0.001 ? (s * 1e6).toFixed(0) + " µs" : a < 1 ? (s * 1000).toFixed(2) + " ms" : s.toFixed(4) + " s"
    }

    Row {
        id: tools
        x: 14; y: 10; spacing: 8
        Text {
            height: 28; verticalAlignment: Text.AlignVCenter
            text: qsTr("Kurven"); color: Pm5.text; font.pixelSize: 14; font.bold: true
            rightPadding: 10
        }
        PmButton { implicitHeight: 28; text: "−"; hint: qsTr("Verkleinern (−)"); onClicked: root.zoom(1.5) }
        PmButton { implicitHeight: 28; text: "+"; hint: qsTr("Vergrößern (+)"); onClicked: root.zoom(1 / 1.5) }
        PmButton { implicitHeight: 28; text: qsTr("Alles"); hint: qsTr("Ganze Aufzeichnung zeigen (F)"); onClicked: view.fit() }
        PmButton {
            implicitHeight: 28; text: qsTr("Live"); checkable: true; checked: view.follow
            hint: qsTr("Dem Ende der Aufzeichnung folgen (L)")
            onClicked: { view.follow = checked; checked = Qt.binding(() => view.follow) }
        }
        PmButton { implicitHeight: 28; accent: Pm5.orange; text: qsTr("Leeren"); hint: qsTr("Alle Kurven und Busse aus der Ansicht nehmen"); onClicked: session.clearWaves() }
        Item { width: 6; height: 1 }
        PmButton {
            readonly property bool waiting: session.triggerState === "armed" || session.triggerState === "fired"
            implicitHeight: 28
            accent: waiting ? Pm5.orange : Pm5.red
            enabled: waiting || session.triggerUsable
            text: session.triggerState === "armed" ? qsTr("Wartet …") : session.triggerState === "fired" ? qsTr("Ausgelöst") : qsTr("Trigger")
            hint: waiting ? qsTr("Abbrechen") : qsTr("Verwirft die Aufzeichnung und wartet auf die Bedingung (T)")
            onClicked: root.trigger()
        }
        Repeater {
            model: [qsTr("vorher"), qsTr("nachher")]
            Row {
                id: time
                required property string modelData
                required property int index
                readonly property real seconds: index ? session.triggerAfter : session.triggerBefore
                spacing: 5
                Text { height: 28; verticalAlignment: Text.AlignVCenter; text: time.modelData; color: Pm5.dim; font.pixelSize: 12 }
                Field {
                    id: input
                    width: 52; height: 28; leftPadding: 8; rightPadding: 8
                    accent: Pm5.red
                    horizontalAlignment: Text.AlignHCenter
                    text: String(time.seconds).replace(".", ",")
                    validator: RegularExpressionValidator { regularExpression: /\d{1,4}([.,]\d{0,3})?/ }
                    onEditingFinished: {
                        const s = Number(text.replace(",", "."))
                        if (time.index) session.triggerAfter = s; else session.triggerBefore = s
                        text = Qt.binding(() => String(time.seconds).replace(".", ","))
                        focus = false
                    }
                }
                Text { height: 28; verticalAlignment: Text.AlignVCenter; text: "s"; color: Pm5.dim; font.pixelSize: 12 }
            }
        }
    }
    function trigger() {
        if (session.triggerState === "armed" || session.triggerState === "fired") session.stop()
        else session.armTrigger()
    }
    function live() { view.follow = true }
    Text {
        anchors { right: parent.right; rightMargin: 18; verticalCenter: tools.verticalCenter }
        visible: x > tools.x + tools.width + 10
        textFormat: Text.StyledText
        font.pixelSize: 13
        color: Pm5.text
        text: view.cursorA < 0 ? "<font color='#28c76f'>━</font> " + qsTr("Eingang") + "&nbsp;&nbsp; <font color='#ff8a00'>━</font> " + qsTr("Ausgang")
                               : view.cursorB < 0 ? qsTr("Umschalt+Klick setzt Cursor B")
                                                  : "B − A = <b>" + root.duration(view.cursorB - view.cursorA) + "</b>"
    }

    Item {
        anchors { fill: parent; topMargin: 46; leftMargin: 8; rightMargin: 12; bottomMargin: 10 }
        ListView {
            id: names
            anchors { left: parent.left; top: parent.top; bottom: parent.bottom; topMargin: root.axis }
            width: root.nameWidth
            clip: true
            model: session.waves
            boundsBehavior: Flickable.StopAtBounds
            delegate: Rectangle {
                id: name
                required property int index
                required property string label
                required property string number
                required property bool output
                required property string value
                required property int trigger
                required property int bits
                required property string match
                required property string finding
                required property int pin
                width: root.nameWidth; height: view.rowHeight
                color: hover.hovered ? Qt.rgba(1, 1, 1, 0.06) : "transparent"
                radius: 8
                HoverHandler { id: hover }
                Rectangle {
                    x: 4; anchors.verticalCenter: parent.verticalCenter
                    width: 3; height: parent.height * 0.5; radius: 1.5
                    color: name.output ? Pm5.orange : Pm5.green
                }
                Column {
                    anchors { left: parent.left; leftMargin: 14; right: parent.right; rightMargin: !name.bits ? 88 : flag.visible ? flag.anchors.rightMargin + flag.width + 6 : chip.width + 14; verticalCenter: parent.verticalCenter }
                    HoverHandler { id: labelHover; enabled: !name.bits; cursorShape: Qt.PointingHandCursor }
                    TapHandler { enabled: !name.bits; onTapped: root.openLine(name.pin) }
                    ToolTip.visible: labelHover.hovered; ToolTip.delay: 500; ToolTip.text: qsTr("Nur diese Leitung schnell abtasten und Daten anzeigen")
                    Text {
                        width: parent.width; elide: Text.ElideRight
                        text: name.label + (name.bits ? "" : " ›")
                        color: labelHover.hovered ? Pm5.green : Pm5.text; font.pixelSize: 12
                    }
                    Text { width: parent.width; elide: Text.ElideRight; text: (name.bits ? name.bits + " Bit  ·  " + name.number : "Pin " + (name.number || "?")) + (name.output ? qsTr("  ·  aus") : qsTr("  ·  ein")) + (name.finding ? "  ·  " + name.finding : name.bits || !session.pinFunction(name.pin) ? "" : "  ·  " + qsTr("möglich: %1").arg(session.pinFunction(name.pin))); color: name.finding ? Pm5.violet : Pm5.grey; font.pixelSize: 10 }
                }
                Rectangle {
                    id: flag
                    readonly property bool set: name.trigger > 0 || name.match.length > 0
                    anchors { right: parent.right; rightMargin: name.bits && !hover.hovered ? Math.max(64, chip.width + 14) : 64; verticalCenter: parent.verticalCenter }
                    width: name.match ? Math.min(90, flagText.implicitWidth + 12) : 20; height: 20; radius: 10
                    visible: set || hover.hovered
                    color: Pm5.alpha(Pm5.red, set ? 0.22 : 0.04)
                    border.color: Pm5.alpha(Pm5.red, set || flagHover.hovered ? 0.9 : 0.35)
                    Text {
                        id: flagText
                        anchors.centerIn: parent
                        width: Math.min(implicitWidth, 80); elide: Text.ElideRight
                        text: name.match ? "=" + name.match : ["T", "↑", "↓", "↕", "1", "0"][name.trigger]
                        color: flag.set ? Pm5.red : Pm5.dim
                        font.pixelSize: 12; font.bold: true
                    }
                    ToolTip.visible: flagHover.hovered; ToolTip.delay: 500; ToolTip.text: qsTr("Triggerbedingung")
                    HoverHandler { id: flagHover; cursorShape: Qt.PointingHandCursor }
                    TapHandler { onTapped: if (name.bits) matchDialog.start(name.index, name.label, name.bits, name.match); else { kinds.row = name.index; kinds.current = name.trigger; kinds.popup(flag, 0, flag.height + 4) } }
                }
                ValueChip {
                    id: chip
                    anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    value: name.value; output: name.output; bus: name.bits > 0
                    visible: !hover.hovered
                }
                Row {
                    visible: hover.hovered
                    anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    spacing: 7
                    Repeater {
                        model: ["▲", "▼", "✕"]
                        Text {
                            id: action
                            required property string modelData
                            required property int index
                            text: modelData; font.pixelSize: 12
                            color: h.hovered ? (index === 2 ? Pm5.red : Pm5.green) : Pm5.dim
                            HoverHandler { id: h; cursorShape: Qt.PointingHandCursor }
                            TapHandler {
                                onTapped: action.index === 2 ? session.waves.removeRow(name.index)
                                                             : session.waves.move(name.index, name.index + (action.index ? 1 : -1))
                            }
                        }
                    }
                }
            }
        }
        WaveView {
            id: view
            anchors { left: names.right; right: parent.right; top: parent.top; bottom: parent.bottom; leftMargin: 6 }
            session: root.sessionObject
            rowHeight: 34
            scrollY: names.contentY
            clip: true
            MouseArea {
                anchors.fill: parent
                property real lastX
                property real pressX
                property bool dragging
                cursorShape: dragging ? Qt.ClosedHandCursor : Qt.CrossCursor
                onPressed: m => { lastX = pressX = m.x; dragging = false }
                onPositionChanged: m => {
                    if (Math.abs(m.x - pressX) > 5) dragging = true
                    if (dragging) { view.pan(m.x - lastX); lastX = m.x }
                }
                onReleased: m => {
                    if (!dragging) view.placeCursor(m.x, m.y, (m.modifiers & Qt.ShiftModifier) !== 0)
                    dragging = false
                }
                onWheel: w => {
                    if (w.modifiers & Qt.ControlModifier)
                        view.zoom(Math.pow(1.2, -w.angleDelta.y / 120), w.x)
                    else if (w.modifiers & Qt.ShiftModifier || w.angleDelta.x !== 0)
                        view.pan((w.angleDelta.x || w.angleDelta.y) * 0.6)
                    else
                        names.contentY = Math.max(0, Math.min(names.contentHeight - names.height, names.contentY - w.angleDelta.y * 0.6))
                }
            }
        }
        Text {
            anchors.centerIn: view
            visible: session.waves.count === 0
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Noch keine Kurven.\nIn der Pin-Liste auf ∿ klicken oder „Alle anzeigen“ wählen.")
            color: Pm5.dim; font.pixelSize: 14; lineHeight: 1.4
        }
    }
    readonly property var sessionObject: session

    Dialog {
        id: matchDialog
        property int row: -1
        property int bits: 0
        property string label
        property bool wrong: false
        readonly property int digits: Math.ceil(bits / 4)
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 360
        padding: 20
        background: Card { accent: Pm5.red; color: Pm5.popup }
        function start(r, l, b, m) { row = r; label = l; bits = b; pattern.text = m; wrong = false; open() }
        function apply() { if (session.waves.setMatch(row, pattern.text)) close(); else wrong = true }
        onOpened: { pattern.forceActiveFocus(); pattern.selectAll() }
        contentItem: Column {
            spacing: 14
            Text { width: parent.width; elide: Text.ElideRight; text: qsTr("Trigger auf %1").arg(matchDialog.label); color: Pm5.text; font.pixelSize: 16; font.bold: true }
            Field {
                id: pattern
                width: parent.width; accent: Pm5.red
                placeholderText: qsTr("Leer = keine Bedingung")
                onTextEdited: matchDialog.wrong = false
                onAccepted: matchDialog.apply()
            }
            Text {
                width: parent.width; wrapMode: Text.WordWrap
                text: matchDialog.wrong ? qsTr("Das passt nicht auf %1 Bit. Erlaubt sind höchstens %2 Hex-Ziffern und X, aber nicht nur X.").arg(matchDialog.bits).arg(matchDialog.digits)
                                        : qsTr("Hex-Wert mit bis zu %1 Ziffern, X steht für eine beliebige Ziffer.").arg(matchDialog.digits)
                color: matchDialog.wrong ? Pm5.red : Pm5.dim; font.pixelSize: 12; lineHeight: 1.2
            }
            Row {
                anchors.right: parent.right
                spacing: 8
                PmButton { text: qsTr("Abbrechen"); accent: Pm5.dim; onClicked: matchDialog.close() }
                PmButton { text: qsTr("Übernehmen"); accent: Pm5.red; onClicked: matchDialog.apply() }
            }
        }
    }

    PmMenu {
        id: kinds
        property int row: -1
        accent: Pm5.red
        options: [qsTr("Keine Bedingung"), qsTr("↑  Steigende Flanke"), qsTr("↓  Fallende Flanke"),
                  qsTr("↕  Beide Flanken"), qsTr("1  High"), qsTr("0  Low")]
        onPicked: choice => session.waves.setTrigger(row, choice)
    }
}
