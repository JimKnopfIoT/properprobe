// SPDX-FileCopyrightText: 2026 JimKnopfIoT
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

// Marks everything that changes the connected device.
Item {
    id: stripe
    implicitHeight: 6
    clip: true
    Repeater {
        model: Math.ceil(stripe.width / 20) + 1
        Rectangle {
            required property int index
            x: index * 20 - 10; y: -8
            width: 9; height: stripe.height + 16
            rotation: 35
            color: Pm5.red
            antialiasing: true
        }
    }
}
