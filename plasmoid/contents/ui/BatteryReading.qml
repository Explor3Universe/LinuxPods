// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Shapes
import org.kde.plasma.components as PC3
import org.kde.kirigami as Kirigami

// Percentage with a caption, e.g. "87%" over "Left". Shows a bolt while charging.
Column {
    id: reading

    required property string caption
    required property int level
    required property bool charging
    required property color color
    property real size: Kirigami.Units.gridUnit * 1.35

    Accessible.role: Accessible.StaticText
    Accessible.name: charging ? i18n("%1: %2%, charging", caption, level)
                              : i18n("%1: %2%", caption, level)

    Row {
        LayoutMirroring.enabled: false // the % follows the number everywhere
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: 1

        PC3.Label {
            id: number
            text: reading.level
            color: reading.color
            font.pixelSize: Math.round(reading.size)
            font.weight: Font.DemiBold
            font.features: { "tnum": 1 }
        }
        PC3.Label {
            anchors.baseline: number.baseline
            text: "%"
            color: reading.color
            opacity: 0.6
            font.pixelSize: Math.round(reading.size * 0.6)
            font.weight: Font.DemiBold
        }
        Shape {
            visible: reading.charging
            anchors.verticalCenter: number.verticalCenter
            width: Math.round(reading.size * 0.5)
            height: Math.round(reading.size * 0.72)
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeWidth: -1
                fillColor: reading.color
                scale: Qt.size(reading.size * 0.5 / 10, reading.size * 0.72 / 16)
                PathSvg { path: "M 7 0 L 1.5 9 L 5 9 L 4 16 L 10 6.5 L 6.2 6.5 Z" }
            }
        }
    }

    PC3.Label {
        anchors.horizontalCenter: parent.horizontalCenter
        text: reading.caption
        font: Kirigami.Theme.smallFont
        opacity: 0.65
    }
}
