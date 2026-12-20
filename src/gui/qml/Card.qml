// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

Rectangle {
    property color accent: Pm5.grey
    radius: 18
    color: Qt.rgba(1, 1, 1, 0.04)
    border.width: 1
    border.color: Pm5.alpha(accent, 0.45)
}
