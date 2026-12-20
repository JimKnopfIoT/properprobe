// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic

TextField {
    id: f
    property color accent: Pm5.green
    color: Pm5.text
    placeholderTextColor: Pm5.grey
    selectionColor: Pm5.alpha(accent, 0.5)
    selectedTextColor: Pm5.text
    font.pixelSize: 13
    leftPadding: 14; rightPadding: 14
    implicitHeight: 34
    background: Rectangle {
        radius: height / 2
        color: Qt.rgba(0, 0, 0, 0.25)
        border.width: 1
        border.color: Pm5.alpha(f.accent, f.activeFocus ? 0.9 : 0.3)
    }
}
