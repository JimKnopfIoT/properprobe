// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls.Basic

AbstractButton {
    id: tile
    property string glyph
    property string title
    property string subtitle
    property color accent: Pm5.orange
    width: 220
    height: 170
    background: Card {
        accent: tile.accent
        color: tile.hovered || tile.down ? Pm5.alpha(tile.accent, 0.14) : Qt.rgba(1, 1, 1, 0.04)
        border.color: Pm5.alpha(tile.accent, tile.hovered || tile.activeFocus ? 0.95 : 0.45)
        Behavior on color { ColorAnimation { duration: 160 } }
    }
    contentItem: Item {
        Column {
            anchors.centerIn: parent
            width: parent.width - 24
            spacing: 8
            Text {
                anchors.horizontalCenter: parent.horizontalCenter
                text: tile.glyph; color: tile.accent; font.pixelSize: 40
            }
            Text {
                width: parent.width; horizontalAlignment: Text.AlignHCenter; elide: Text.ElideRight
                text: tile.title; color: Pm5.text; font.pixelSize: 17; font.bold: true
            }
            Text {
                width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
                maximumLineCount: 2; elide: Text.ElideRight
                text: tile.subtitle; color: Pm5.dim; font.pixelSize: 13
            }
        }
    }
    HoverHandler { cursorShape: Qt.PointingHandCursor }
}
