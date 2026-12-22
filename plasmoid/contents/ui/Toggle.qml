// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

// Switch drawn in the popup's ink.
T.Switch {
    id: toggle
    property int gu: Kirigami.Units.gridUnit

    required property color ink
    required property color paper

    implicitWidth: Math.round(toggle.gu * 2.2)
    implicitHeight: Math.round(toggle.gu * 1.25)
    hoverEnabled: true

    indicator: Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: toggle.checked ? toggle.ink
                              : Qt.alpha(Kirigami.Theme.textColor, toggle.hovered ? 0.26 : 0.18)
        Behavior on color { ColorAnimation { duration: Kirigami.Units.shortDuration } }

        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            visible: toggle.visualFocus
            radius: height / 2
            color: "transparent"
            border.width: 2
            border.color: Kirigami.Theme.focusColor
        }

        Rectangle {
            readonly property real inset: 3
            width: parent.height - inset * 2
            height: width
            radius: width / 2
            y: inset
            x: inset + toggle.visualPosition * (parent.width - width - inset * 2)
            color: toggle.checked ? toggle.paper : Qt.alpha(toggle.ink, 0.6)
            Behavior on x {
                enabled: !toggle.down
                NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic }
            }
        }
    }
}
