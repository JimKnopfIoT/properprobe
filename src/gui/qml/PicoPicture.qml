// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick 2.6

// A Raspberry Pi Pico from above, USB at the left (or at the top if upright), with the channels to use or
// the pins that were found. The same file is used on the phone (Qt 5.6).
Canvas {
    id: root
    property var pins: ({})   // channels as tdi, tdo, tck, tms, swclk, swdio or txd, rxd; empty: none found yet
    property bool swd: false
    property bool uart: false
    property int channels: 16 // in use, from 0 on
    property bool upright: false // for a narrow screen
    readonly property real unit: width / (upright ? 480 : 900)
    height: (upright ? 740 : 224) * unit
    implicitHeight: height
    onPinsChanged: requestPaint()
    onSwdChanged: requestPaint()
    onUartChanged: requestPaint()
    onUprightChanged: requestPaint()
    onChannelsChanged: requestPaint()
    onWidthChanged: requestPaint()

    // The pin of a channel. Every fifth pin from 3 on is ground.
    function pinOf(channel) { return channel + 1 + Math.floor((channel + 2) / 4) }
    function found() {
        var all = uart ? [["TXD", pins.txd, "#2ecc71"], ["RXD", pins.rxd, "#4db8ff"]]
                : swd ? [["SWCLK", pins.swclk, "#ff9500"], ["SWDIO", pins.swdio, "#b58cff"]]
                      : [["TDI", pins.tdi, "#4db8ff"], ["TDO", pins.tdo, "#2ecc71"], ["TCK", pins.tck, "#ff9500"], ["TMS", pins.tms, "#b58cff"]]
        return all.filter(function(s) { return s[1] !== undefined && s[1] >= 0 })
    }
    onPaint: {
        var c = getContext("2d")
        c.reset()
        c.scale(unit, unit)
        c.textAlign = "center"
        c.textBaseline = "middle"
        function box(x, y, w, h, r, fill, line) {
            c.beginPath()
            c.roundedRect(x, y, w, h, r, r)
            c.fillStyle = fill
            c.fill()
            c.strokeStyle = line
            c.lineWidth = 1.5
            c.stroke()
        }
        function text(s, x, y, size, color, bold) {
            c.font = (bold ? "bold " : "") + size + "px sans-serif"
            c.fillStyle = color
            c.fillText(s, x, y)
        }
        function place(pin) { return upright ? 60 + (pin - 1) * 34 : 66 + (pin - 1) * 42 }
        // A pin with its name, and the wire if it has a signal.
        function pin(number, name, fill, line, color, signal) {
            var at = place(number)
            if (upright) {
                box(130, at - 15, 74, 30, 5, fill, line)
                text(name, 167, at + 1, 19, color, signal !== "" || name === "GND")
            } else {
                box(at - 19, 118, 38, 38, 5, fill, line)
                text(name, at, 137, name === "GND" ? 14 : 13, color, signal !== "" || name === "GND")
            }
            if (signal !== "") wire(at, signal, fill)
        }

        if (upright) {
            box(116, 22, 340, 710, 14, "#14291f", "#2ecc71")
            box(242, 6, 88, 50, 5, "#2a2d36", "#8a8f9c")
            text("USB", 286, 31, 19, "#d5d7de", false)
            text("Raspberry", 316, 330, 24, "#2ecc71", true)
            text("Pi Pico", 316, 360, 24, "#2ecc71", true)
            text("blueTag", 316, 394, 19, "#8a8f9c", false)
            text("3,3 V", 316, 420, 19, "#8a8f9c", false)
        } else {
            box(30, 8, 862, 160, 12, "#14291f", "#2ecc71")
            box(12, 66, 56, 44, 5, "#2a2d36", "#8a8f9c")
            text("USB", 40, 88, 14, "#d5d7de", false)
            text("Raspberry Pi Pico", 466, 74, 20, "#2ecc71", true)
            text("blueTag  ·  3,3 V", 466, 98, 14, "#8a8f9c", false)
        }
        for (var i = 1; i <= 20; ++i) // not used
            if (upright) box(426, place(i) - 9, 18, 18, 3, "#1b1e26", "#3a3e4a")
            else box(place(i) - 9, 18, 18, 18, 3, "#1b1e26", "#3a3e4a")

        var signals = found()
        for (var g = 3; g <= 18; g += 5)
            pin(g, "GND", "#d5d7de", "#d5d7de", "#101218", g === 3 && signals.length > 0 ? "GND" : "")
        for (var ch = 0; ch < 16; ++ch) {
            var used = signals.length === 0 && ch < channels, hit = null
            for (var k = 0; k < signals.length; ++k)
                if (signals[k][1] === ch) hit = signals[k]
            pin(pinOf(ch), "GP" + ch, hit ? hit[2] : "#1b1e26", hit ? hit[2] : used ? "#4db8ff" : "#3a3e4a",
                hit ? "#101218" : used ? "#d5d7de" : "#8a8f9c", hit ? hit[0] : "")
        }
        function wire(x, name, color) {
            c.beginPath()
            if (upright) {
                c.moveTo(130, x)
                c.lineTo(84, x)
            } else {
                c.moveTo(x, 156)
                c.lineTo(x, 194)
            }
            c.strokeStyle = color
            c.lineWidth = 3
            c.stroke()
            if (upright) text(name, 42, x + 1, name.length > 3 ? 20 : 24, color, true)
            else text(name, x, 207, name.length > 3 ? 12 : 17, color, true)
        }
    }
}
