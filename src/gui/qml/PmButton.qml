// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: control
    property color accent: Pm5.green
    property string hint
    implicitHeight: 34
    implicitWidth: Math.max(34, label.implicitWidth + 28)
    opacity: enabled ? 1 : 0.35
    ToolTip.visible: hovered && hint.length > 0
    ToolTip.text: hint
    ToolTip.delay: 500
    background: Rectangle {
        radius: height / 2
        color: Pm5.alpha(control.accent, control.down || control.checked ? 0.28 : control.hovered ? 0.14 : 0.05)
        border.width: 1
        border.color: Pm5.alpha(control.accent, control.hovered || control.checked || control.activeFocus ? 0.95 : 0.5)
        Behavior on color { ColorAnimation { duration: 120 } }
    }
    contentItem: Text {
        id: label
        text: control.text
        color: control.accent
        font.pixelSize: 13
        font.weight: Font.Medium
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
