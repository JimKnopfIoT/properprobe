// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic

// One pin, sampled as fast as possible, and what its pattern means.
Window {
    id: root
    property int pin: -1
    property string name
    property var report: ({ kind: "unknown", rate: 0, edges: 0, wave: [], samples: 0, text: "", hex: "", baud: 0, seconds: 0, median: 0, shortest: 0 })
    readonly property bool measured: report.rate > 0
    width: 760; height: 600
    minimumWidth: 480; minimumHeight: 420
    color: "#171820"
    title: session.pinLabel(pin) + " – ProperProbe"

    function show(p) {
        pin = p
        name = session.pinLabel(p)
        report = session.lineReport()
        session.start()
        session.watchLine(p)
        visible = true
        raise()
        requestActivate()
    }
    onVisibleChanged: if (!visible) session.watchLine(-1)
    Connections {
        target: session
        function onStateChanged() { if (session.state === "idle") root.close() }
        function onDevicesChanged() { // the pins have new numbers
            if (!root.visible) return
            const p = session.findPin(root.name)
            if (p >= 0) root.show(p); else root.close()
        }
    }
    Shortcut { sequence: "Escape"; onActivated: root.close() }

    function duration(s) {
        return s < 0.001 ? (s * 1e6).toFixed(1) + " µs" : s < 1 ? (s * 1000).toFixed(2) + " ms" : s.toFixed(2) + " s"
    }
    function hertz(f) { return f < 1000 ? f.toFixed(1) + " Hz" : (f / 1000).toFixed(2) + " kHz" }

    readonly property string headline: !measured ? (session.demo ? qsTr("Nur mit echtem Adapter") : session.running ? qsTr("Messung beginnt") : qsTr("Angehalten"))
        : report.kind === "quiet" ? (report.level ? qsTr("Ruhig, High") : qsTr("Ruhig, Low"))
        : report.kind === "fast" ? qsTr("Zu schnell")
        : report.kind === "clock" ? qsTr("Takt %1").arg(hertz(report.frequency))
        : report.kind === "uart" ? qsTr("Vermutlich UART, %1 Baud").arg(report.baud)
        : qsTr("Kein bekanntes Muster")
    readonly property string explanation: !measured ? (session.demo ? qsTr("Das Demo-Board kann eine Leitung nicht schnell abtasten.")
                                                                   : qsTr("Geht mit J-Link und FT2232H-Adaptern wie dem Olimex ARM-USB-TINY-H."))
        : report.kind === "quiet" ? qsTr("In der Messzeit kam kein Wechsel.")
        : report.kind === "fast" ? qsTr("Die Pulse sind kürzer als der Abstand der Abtastungen. Die Daten lassen sich so nicht lesen.")
        : report.kind === "clock" ? qsTr("Gleichmäßige Pulse, %1 % der Zeit High (Takt oder PWM)").arg(Math.round(report.duty * 100))
        : report.kind === "uart" ? (report.hex.length > 0 ? qsTr("8 Datenbits, keine Parität. Zwischen den Messfenstern fehlen Daten.")
                                                        : qsTr("Die Bitlänge passt, aber ohne Pausen ist nicht erkennbar, wo ein Byte beginnt."))
        : qsTr("Es gibt Wechsel, aber sie passen weder zu einem Takt noch zu UART.")

    Timer {
        interval: 500; repeat: true
        running: root.visible
        onTriggered: { root.report = session.lineReport(); plot.requestPaint() }
    }

    Flickable {
        anchors { fill: parent; margins: 16 }
        contentHeight: content.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        Column {
            id: content
            width: parent.width - 10
            spacing: 12
            Row {
                spacing: 12
                Text { text: session.pinLabel(root.pin); color: Pm5.text; font.pixelSize: 24; font.bold: true }
                Text { anchors.baseline: parent.children[0].baseline; text: session.pinFunction(root.pin) ? qsTr("möglich: %1").arg(session.pinFunction(root.pin)) : ""; color: Pm5.blue; font.pixelSize: 14 }
            }
            Card {
                width: parent.width
                height: texts.height + 32
                accent: root.report.kind === "fast" ? Pm5.orange : Pm5.green
                Column {
                    id: texts
                    anchors { left: parent.left; right: parent.right; top: parent.top; margins: 16 }
                    spacing: 6
                    Text {
                        width: parent.width; wrapMode: Text.WordWrap
                        text: root.headline; font.pixelSize: 20
                        color: root.report.kind === "fast" ? Pm5.orange : root.report.kind === "uart" || root.report.kind === "clock" ? Pm5.green : Pm5.text
                    }
                    Text { width: parent.width; wrapMode: Text.WordWrap; text: root.explanation; color: Pm5.dim; font.pixelSize: 13 }
                    Text {
                        width: parent.width; wrapMode: Text.WordWrap
                        visible: root.measured
                        color: Pm5.blue; font.pixelSize: 12
                        text: qsTr("%1 Abtastungen/s  ·  %2 Wechsel in %3").arg(Math.round(root.report.rate)).arg(root.report.edges).arg(root.duration(root.report.seconds))
                              + (root.report.median > 0 ? "\n" + qsTr("Pulse: kürzester %1, typisch %2").arg(root.duration(root.report.shortest)).arg(root.duration(root.report.median)) : "")
                    }
                }
            }
            Text {
                visible: root.measured
                text: qsTr("Letztes Messfenster, %1").arg(root.duration(root.report.samples / root.report.rate))
                color: Pm5.dim; font.pixelSize: 12
            }
            Canvas {
                id: plot
                visible: root.measured
                width: parent.width; height: 90
                onPaint: {
                    const c = getContext("2d"), r = root.report
                    c.clearRect(0, 0, width, height)
                    if (!r.samples) return
                    c.strokeStyle = Pm5.green; c.lineWidth = 1.5
                    c.beginPath()
                    let at = 0, high = false
                    for (let i = 0; i < r.wave.length; ++i) {
                        if (i === 0 && r.wave[0] === 0) { high = true; continue } // starts high
                        const y = high ? 4 : height - 4
                        if (at === 0) c.moveTo(0, y); else c.lineTo(at / r.samples * width, y)
                        at += r.wave[i]
                        c.lineTo(at / r.samples * width, y)
                        high = !high
                    }
                    c.stroke()
                }
            }
            Repeater {
                model: root.report.hex.length > 0 ? [[qsTr("Text"), root.report.text], [qsTr("Hex"), root.report.hex]] : []
                Column {
                    required property var modelData
                    width: content.width
                    spacing: 4
                    Text { text: modelData[0]; color: Pm5.dim; font.pixelSize: 12 }
                    TextEdit {
                        width: parent.width
                        text: modelData[1]; textFormat: TextEdit.PlainText
                        readOnly: true; selectByMouse: true
                        color: Pm5.text; font.family: "monospace"; font.pixelSize: 13
                        wrapMode: TextEdit.WrapAnywhere
                    }
                }
            }
        }
    }
}
