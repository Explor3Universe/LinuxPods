// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Templates as T
import org.kde.kirigami as Kirigami

T.Slider {
    id: slider
    property int gu: Kirigami.Units.gridUnit

    required property color ink

    implicitWidth: slider.gu * 8
    implicitHeight: Math.round(slider.gu * 1.25)
    from: 0
    to: 100
    stepSize: 1
    snapMode: T.Slider.SnapAlways

    // Plasma's own slider does the same: wheelEnabled ignores the step size.
    MouseArea {
        property int turned: 0
        anchors.fill: parent
        acceptedButtons: Qt.NoButton
        onWheel: wheel => {
            const before = slider.value;
            turned += (wheel.angleDelta.y || -wheel.angleDelta.x) * (wheel.inverted ? -1 : 1);
            for (; turned >= 120; turned -= 120)
                slider.increase();
            for (; turned <= -120; turned += 120)
                slider.decrease();
            if (slider.value !== before)
                slider.moved();
        }
    }

    background: Rectangle {
        y: Math.round((slider.height - height) / 2)
        width: slider.width
        height: 4
        radius: 2
        color: Qt.alpha(Kirigami.Theme.textColor, 0.18)

        Rectangle {
            readonly property real middle: slider.handle.x + slider.handle.width / 2
            x: slider.mirrored ? middle : 0
            width: slider.mirrored ? parent.width - middle : middle
            height: parent.height
            radius: parent.radius
            color: slider.ink
        }
    }

    handle: Rectangle {
        x: slider.visualPosition * (slider.width - width)
        y: Math.round((slider.height - height) / 2)
        width: Math.round(slider.gu * 0.85)
        height: width
        radius: width / 2
        color: slider.ink
        scale: slider.pressed ? 1.2 : 1
        Behavior on scale { NumberAnimation { duration: Kirigami.Units.shortDuration } }

        Rectangle {
            anchors.fill: parent
            anchors.margins: -3
            visible: slider.visualFocus
            radius: width / 2
            color: "transparent"
            border.width: 2
            border.color: Kirigami.Theme.focusColor
        }
    }
}
