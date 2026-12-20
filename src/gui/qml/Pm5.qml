// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

pragma Singleton
import QtQuick

// Colours of harbour-pm5
QtObject {
    readonly property color green: "#28c76f"
    readonly property color orange: "#ff8a00"
    readonly property color red: "#ff4d4d"
    readonly property color blue: "#4db8ff"
    readonly property color violet: "#b58cff"
    readonly property color grey: "#6b6f7a"
    readonly property color text: "#ffffff"
    readonly property color dim: "#9a9ca5"
    readonly property color popup: "#1b1c24"

    function alpha(c, a) { return Qt.rgba(c.r, c.g, c.b, a) }
    function level(v) {
        return v === "1" ? green : v === "0" ? dim : v === "–" ? red : blue
    }
}
