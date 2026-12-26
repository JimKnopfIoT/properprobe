// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The JTAGulator or a Pico with blueTag: finds the pins of an unknown board.
// After that the board is used with it or with a faster adapter.
Item {
    id: root
    signal closed()
    signal updateFirmware()
    readonly property var s: session.pinSearch
    property string port: ""
    property bool husky: false
    property string kind: "jtag"
    readonly property bool pico: s.isBlueTag(port)
    onPicoChanged: {
        if (!pico) return
        if (kind === "bypass") kind = "jtag"
        if (Number(last.text) > 15) last.text = "15"
    }
    readonly property int needed: kind === "uart" ? 1 : kind === "swd" ? 2 : pico || kind === "bypass" ? 4 : 3
    function choose() { // the first real device, if there is one
        if (!s.ports.some(p => p.path === port)) port = s.ports.length ? s.ports[0].path : ""
    }
    function show() { if (!s.busy) { s.refresh(); understood.checked = false } choose() }
    function begin() { log.clear(); s.start(port, Number(volts.text.replace(",", ".")), pico ? 0 : Number(first.text), Number(last.text), kind) }
    function demo(what) { // for screenshots
        show(); port = "sim"
        terminalToo = what === "terminal"
        if (what.startsWith("pico")) { // a real one
            port = s.ports[0].path; last.text = "3"
            if (what === "pico-wires") return
            terminalToo = what === "pico-uart"
            if (terminalToo) { last.text = "7"; kind = "uart" }
            what = ""
        }
        if (what === "terminal") what = "uart"
        if (what) kind = what
        if (what === "bypass") { first.text = "2"; last.text = "13" }
        if (what === "uart") { first.text = "16"; last.text = "19" }
        understood.checked = true; begin()
    }

    property bool terminalToo: false
    Connections {
        target: root.s
        function onChanged() {
            if (!root.terminalToo || !root.s.done || root.s.busy) return
            root.terminalToo = false
            root.s.openTerminal(0); root.s.send("\r")
        }
    }

    component Heading: Text { color: Pm5.text; font.pixelSize: 15; font.bold: true }
    component Label: Text { color: Pm5.dim; font.pixelSize: 13 }
    component Note: Text { width: parent.width; wrapMode: Text.WordWrap; color: Pm5.dim; font.pixelSize: 12; lineHeight: 1.25 }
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
            readonly property bool found: root.s.done && root.s.results.length > 0
            accent: root.s.busy ? Pm5.blue : found ? Pm5.green : Pm5.orange
            RowLayout {
                anchors { fill: parent; leftMargin: 18; rightMargin: 18 }
                spacing: 16
                Orb { accent: header.accent; pulsing: root.s.busy }
                Column {
                    Layout.fillWidth: true
                    spacing: 3
                    Text {
                        text: root.s.terminal ? "TERMINAL" : root.s.busy ? qsTr("SUCHE LÄUFT") : header.found ? qsTr("GEFUNDEN") : "READY"
                        color: header.accent; font.pixelSize: 19; font.bold: true
                    }
                    Text { text: (root.pico ? "Raspberry Pi Pico, blueTag" : "JTAGulator") + (root.s.firmware ? "  ·  Firmware " + root.s.firmware : ""); color: Pm5.text; font.pixelSize: 13; opacity: 0.85 }
                    Text {
                        width: parent.width; elide: Text.ElideRight; font.pixelSize: 12
                        text: root.s.terminal ? "" : root.s.busy ? root.s.step + (root.s.progress > 0 ? "  " + Math.round(root.s.progress * 100) + " %" : "") : root.s.message
                        color: root.s.busy ? Pm5.blue : Pm5.orange
                    }
                }
                PmButton { visible: root.s.busy; accent: Pm5.orange; text: root.s.terminal ? qsTr("Terminal schließen") : qsTr("Abbrechen"); onClicked: root.s.cancel() }
                PmButton { visible: !root.s.busy && !root.pico; accent: Pm5.blue; text: qsTr("Firmware …"); hint: qsTr("Neue Firmware für JTAGulator oder Husky"); onClicked: root.updateFirmware() }
                PmButton { visible: !root.s.busy; accent: Pm5.dim; text: qsTr("Zur Startseite"); onClicked: root.closed() }
            }
            Rectangle {
                visible: root.s.busy && !root.s.terminal
                anchors { left: parent.left; bottom: parent.bottom; leftMargin: 18; bottomMargin: 5 }
                width: (parent.width - 36) * root.s.progress; height: 3; radius: 2; color: Pm5.blue
            }
        }
        RowLayout {
            spacing: 12
            Card {
                Layout.preferredWidth: 310; Layout.maximumWidth: 310; Layout.fillHeight: true
                accent: Pm5.orange
                Flickable {
                    anchors { fill: parent; margins: 16 }
                    contentHeight: settings.height; clip: true; boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    Column {
                        id: settings
                        width: parent.width
                        spacing: 10
                        enabled: !root.s.busy
                        opacity: enabled ? 1 : 0.5
                        Heading { text: qsTr("Pins suchen") }
                        Flow {
                            width: parent.width; spacing: 8
                            Repeater {
                                model: root.s.ports
                                PmButton {
                                    required property var modelData
                                    text: modelData.name; checked: root.port === modelData.path
                                    accent: checked ? Pm5.green : Pm5.dim
                                    onClicked: root.port = modelData.path
                                }
                            }
                            PmButton { text: "⟳"; accent: Pm5.blue; hint: qsTr("Anschlüsse neu suchen"); onClicked: { root.s.refresh(); root.choose() } }
                        }
                        Label { text: qsTr("Suche nach") }
                        Flow {
                            width: parent.width; spacing: 8
                            Repeater {
                                model: [["jtag", "JTAG"], ["uart", "UART"], ["swd", "SWD"], ["bypass", qsTr("JTAG ohne Kennung")]]
                                PmButton {
                                    required property var modelData
                                    visible: !root.pico || modelData[0] !== "bypass"
                                    text: modelData[1]; checked: root.kind === modelData[0]
                                    accent: checked ? Pm5.green : Pm5.dim
                                    onClicked: root.kind = modelData[0]
                                }
                            }
                        }
                        Note {
                            visible: root.kind !== "jtag"
                            text: root.kind === "bypass" ? qsTr("Findet auch Chips, die keine Kennung liefern, dauert aber viel länger. Wähle so wenige Kanäle wie möglich. Dauer für diese Kanäle: %1").arg(root.s.bypassTime(Number(first.text), Number(last.text)))
                                : root.kind === "uart" ? qsTr("Lauscht bis zu 30 Sekunden auf den gewählten Kanälen. Viele Boards melden sich nur beim Einschalten: dann nach dem Start der Suche einmal aus- und einschalten. Ein Programm, das nur im RAM liegt, geht dabei verloren.")
                                                       : qsTr("Zuerst nach JTAG suchen: Die SWD-Suche schaltet viele Chips um, sie antworten dann erst nach dem Aus- und Einschalten wieder auf JTAG.") + (root.pico ? "" : " " + qsTr("Bis Revision B findet der JTAGulator SWD oft nicht, weil er 1 kΩ in jeder Leitung hat."))
                        }
                        Note { visible: root.pico; color: Pm5.orange; text: qsTr("Der Pico arbeitet nur mit 3,3 V und hat keine Schutzschaltung. Nie an Leitungen mit 5 V anschließen.") }
                        Label { visible: !root.pico; text: qsTr("Pegel des Boards in Volt") }
                        Row {
                            visible: !root.pico
                            spacing: 8
                            Field { id: volts; width: 60; text: "3.3"; validator: RegularExpressionValidator { regularExpression: /1[.,][4-9]|2([.,]\d)?|3([.,][0-3])?/ } }
                            Repeater {
                                model: ["1.8", "2.5", "3.3"]
                                PmButton { required property string modelData; text: modelData; accent: Pm5.dim; onClicked: volts.text = modelData }
                            }
                        }
                        Label { text: root.pico ? qsTr("Kanäle, immer ab GP0") : qsTr("Kanäle") }
                        Row {
                            spacing: 8
                            Field { id: first; visible: !root.pico; width: 60; text: "0"; validator: IntValidator { bottom: 0; top: 23 } }
                            Label { anchors.verticalCenter: parent.verticalCenter; text: root.pico ? qsTr("GP0 bis GP") : qsTr("bis") }
                            Field { id: last; width: 60; text: "23"; validator: IntValidator { bottom: 0; top: 23 } }
                        }
                        RiskCheck {
                            id: understood
                            width: parent.width; leftPadding: 0
                            text: qsTr("Die Suche legt Signale an die gewählten Kanäle, das Board verträgt das")
                        }
                        PmButton {
                            width: parent.width
                            risky: true; text: qsTr("Suche starten")
                            enabled: understood.checked && root.port.length > 0 && volts.acceptableInput && first.acceptableInput && last.acceptableInput
                                     && Number(last.text) - (root.pico ? 0 : Number(first.text)) + 1 >= root.needed && (!root.pico || Number(last.text) < 16)
                            onClicked: root.begin()
                        }
                    }
                }
            }
            Flickable {
                Layout.fillWidth: true; Layout.fillHeight: true
                contentHeight: page.height; clip: true; boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                Column {
                    id: page
                    width: parent.width
                    spacing: 12

            Section {
                visible: root.s.results.length === 0
                accent: Pm5.violet
                Heading { text: qsTr("Anschließen") }
                PicoPicture { visible: root.pico; width: Math.min(parent.width, 900); channels: Number(last.text) + 1 }
                WiringPicture { visible: !root.pico; width: parent.width; plug: false; first: Number(first.text); last: Number(last.text) }
                Note {
                    text: root.pico ? qsTr("• Blau umrandet: die Kanäle, auf denen gesucht wird. Mit GP0 anfangen und keinen auslassen, dann geht es am schnellsten.\n• GND mit GND des Boards verbinden, 3V3 und VBUS frei lassen.\n• Kurze, einzelne Drähte nehmen.")
                                    : qsTr("• Blau umrandet: die Kanäle, auf denen gesucht wird. An die unbekannten Punkte damit, vorher deren Spannung messen.\n• GND mit GND des Boards verbinden, VADJ frei lassen.\n• Kurze, einzelne Drähte mit Abstand zueinander, möglichst auf weit entfernten Kanälen.")
                }
            }

                    Text {
                    visible: root.s.kind === "swd" && !root.s.busy && (root.s.done || root.s.message.length > 0)
                    width: parent.width; wrapMode: Text.WordWrap; color: Pm5.orange; font.pixelSize: 13
                    text: qsTr("Board jetzt einmal stromlos machen, bevor du JTAG benutzt.")
                }

                Section {
                    visible: root.s.terminal || log.length > 0
                    accent: root.s.terminal ? Pm5.green : Pm5.grey
                    Heading { text: qsTr("Terminal") + (root.s.terminal ? "" : "  ·  " + qsTr("geschlossen")) }
                    Rectangle {
                        width: parent.width; height: 300; radius: 10
                        color: "#101116"; border.color: Pm5.alpha(Pm5.grey, 0.5)
                        ScrollView {
                            id: scroll
                            anchors { fill: parent; margins: 8 }
                            TextArea {
                                id: log
                                readOnly: true; textFormat: TextEdit.PlainText; wrapMode: TextEdit.WrapAnywhere
                                color: Pm5.text; font.family: "monospace"; font.pixelSize: 13
                                selectionColor: Pm5.alpha(Pm5.green, 0.5)
                                background: null
                            }
                        }
                        Connections {
                            target: root.s
                            function onReceived(text) {
                                if (log.length > 200000) log.remove(0, 50000)
                                log.insert(log.length, text)
                                log.cursorPosition = log.length
                            }
                        }
                    }
                    Row {
                        width: parent.width; spacing: 8
                        enabled: root.s.terminal
                        Field {
                            id: input
                            width: parent.width - ending.width - clear.width - 16
                            placeholderText: qsTr("Eingabe, mit Enter senden")
                            onAccepted: { root.s.send(text + ["\r", "\n", "\r\n"][ending.mode]); clear() }
                        }
                        PmButton {
                            id: ending
                            property int mode: 0
                            accent: Pm5.dim; text: ["CR", "LF", "CR LF"][mode]; hint: qsTr("Zeilenende, das mit gesendet wird")
                            onClicked: mode = (mode + 1) % 3
                        }
                        PmButton { id: clear; accent: Pm5.orange; text: qsTr("Löschen"); onClicked: log.clear() }
                    }
                }

                Section {
                    visible: root.s.done && root.s.results.length === 0
                    accent: Pm5.orange
                    Heading { text: root.s.kind === "uart" ? qsTr("Kein UART gefunden") : root.s.kind === "swd" ? qsTr("Kein SWD gefunden") : qsTr("Kein JTAG gefunden") }
                    Note {
                        text: root.s.kind === "uart" ? qsTr("• Ist das Board eingeschaltet, GND verbunden und der Pegel richtig?\n• Meldet sich das Board nur beim Start, während der Suche aus- und einschalten.\n• Kurze Meldungen verpasst der JTAGulator leicht: noch einmal suchen oder einen Kanal mit kleinerer Nummer nehmen.")
                              : qsTr("• Ist das Board eingeschaltet, GND verbunden und der Pegel richtig?\n• Hält ein Reset den Chip fest, oder ist der Anschluss abgeschaltet?\n• Auch die anderen Sucharten versuchen, nach SWD erst das Board stromlos machen.\n• Lange Drähte stören den Takt: kürzere nehmen und noch einmal versuchen.")
                    }
                }

                Repeater {
                    model: root.s.results
                    Section {
                        id: result
                        required property var modelData
                        readonly property var m: modelData
                        required property int index
                        readonly property bool swd: m.swclk !== undefined
                        readonly property bool uart: m.txd !== undefined
                        readonly property bool jtag: !swd && !uart
                        accent: m.reliable ? Pm5.green : Pm5.orange
                        Text {
                            text: (result.uart ? qsTr("UART gefunden") : result.swd ? qsTr("SWD gefunden") : qsTr("JTAG gefunden")) + (result.m.reliable ? "" : qsTr(", aber die Verbindung ist gestört"))
                            color: result.m.reliable ? Pm5.green : Pm5.orange; font.pixelSize: 18; font.bold: true
                        }
                        Repeater {
                            model: result.m.ids
                            Row {
                                id: chip
                                required property var modelData
                                required property int index
                                spacing: 12
                                Text { text: qsTr("Chip %1").arg(chip.index); color: Pm5.dim; font.pixelSize: 13 }
                                Text { text: chip.modelData.id; color: Pm5.text; font.pixelSize: 13; font.family: "monospace" }
                                Text { text: chip.modelData.text; color: Pm5.text; font.pixelSize: 13 }
                                Text {
                                    text: qsTr("%1 von %2 Messungen gleich").arg(chip.modelData.votes).arg(result.m.reads)
                                    color: chip.modelData.votes === result.m.reads ? Pm5.green : Pm5.orange; font.pixelSize: 13
                                }
                            }
                        }
                        Text {
                            visible: !!result.m.chips
                            text: qsTr("%1 Chips ohne Kennung, %2 von %3 Tests bestanden").arg(result.m.chips ?? 0).arg(result.m.passed ?? 0).arg(result.m.reads)
                            color: Pm5.text; font.pixelSize: 13
                        }
                        Note {
                            visible: !result.uart && !result.m.reliable
                            text: qsTr("Die Kennung kommt nicht jedes Mal gleich an, meist sind die Drähte zu lang oder TDO stört den Takt. Die Belegung stimmt trotzdem fast immer. Kürzere Drähte nehmen, TCK von TDO fernhalten, dann neu suchen.")
                        }

                        Text {
                            visible: result.uart
                            text: qsTr("%1 Baud, 8N1").arg(result.m.baud ?? 0) + (result.m.rxd < 0 ? "  ·  " + qsTr("keine Leitung gefunden, auf der das Board antwortet") : "")
                            color: Pm5.text; font.pixelSize: 13
                        }
                        Text {
                            visible: result.uart && text.length > 0
                            width: parent.width; wrapMode: Text.WrapAnywhere; maximumLineCount: 4; elide: Text.ElideRight
                            textFormat: Text.PlainText; text: result.m.sample ?? ""
                            color: Pm5.dim; font.pixelSize: 12; font.family: "monospace"
                        }
                        PmButton {
                            visible: result.uart && !!result.m.terminal
                            enabled: !root.s.busy
                            text: qsTr("Terminal öffnen"); accent: Pm5.green
                            onClicked: { log.clear(); root.s.openTerminal(result.index) }
                        }
                        Row {
                            visible: result.jtag && result.m.tdi >= 0
                            spacing: 12
                            PmButton {
                                text: root.pico ? qsTr("Mit dem Pico verbinden") : qsTr("Mit dem JTAGulator verbinden"); accent: Pm5.green
                                enabled: !root.s.busy && !session.busy
                                onClicked: root.port === "sim" ? session.openDemo() : session.openAdapter(root.s.adapter(), root.s.address(result.index), 0)
                            }
                            Label { anchors.verticalCenter: parent.verticalCenter; text: root.pico ? qsTr("ohne Umstecken, etwa 800 Bilder/s, dauert 7 Sekunden") : qsTr("sofort und ohne Umstecken, aber nur etwa 20 Bilder/s") }
                        }
                        Heading { visible: !root.pico; text: result.uart ? qsTr("Oder mit einem eigenen Adapter") : result.swd ? qsTr("Umstecken") : qsTr("Oder umstecken auf einen schnelleren Adapter") }
                        Row {
                            visible: result.jtag && !root.pico
                            spacing: 8
                            PmButton { text: "Olimex / J-Link"; checked: !root.husky; accent: checked ? Pm5.green : Pm5.dim; onClicked: root.husky = false }
                            PmButton { text: "ChipWhisperer Husky"; checked: root.husky; accent: checked ? Pm5.green : Pm5.dim; onClicked: root.husky = true }
                        }
                        PicoPicture { visible: root.pico; width: Math.min(parent.width, 900); pins: result.m; swd: result.swd; uart: result.uart }
                        WiringPicture { visible: !root.pico; width: parent.width; pins: result.m; swd: result.swd; uart: result.uart; husky: root.husky && result.jtag; level: volts.text }
                        Note {
                            visible: result.jtag && result.m.tdi < 0
                            color: Pm5.orange
                            text: qsTr("TDI wurde nicht gefunden. Zum Beobachten der Pins wird es gebraucht.")
                        }
                        Note { visible: !result.uart && !root.pico; text: qsTr("Blick von oben auf die Stifte, Kerbe oben, Stift 1 rechts oben. Die Buchse am Flachbandkabel ist von vorn gesehen spiegelverkehrt. VADJ bleibt frei.") }
                        Note {
                            visible: !root.pico || !result.jtag
                            text: result.uart ? qsTr("TXD und RXD sind aus Sicht des Boards benannt: Sein TXD kommt an RX des Adapters. Der Adapter muss den Pegel des Boards haben.")
                                : result.swd ? qsTr("ProperProbe selbst arbeitet nur mit JTAG, für SWD zum Beispiel OpenOCD nehmen. Oft sind es dieselben Leitungen: SWCLK ist TCK, SWDIO ist TMS.")
                                : root.husky ? qsTr("Der Husky arbeitet mit 3,3 V. Er braucht die Datei bitstream.bit aus der ChipWhisperer-Software 7 in Dokumente oder Downloads.")
                                             : qsTr("Vorher prüfen, ob der Adapter den Pegel des Boards verträgt.")
                        }
                        PmButton {
                            visible: result.jtag && !root.pico
                            text: qsTr("Umgesteckt, Adapter suchen"); accent: Pm5.green
                            enabled: !session.busy
                            onClicked: { session.refreshAdapters(); root.closed() }
                        }
                    }
                }
                }
            }
        }
    }
}
