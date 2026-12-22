// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Shapes
import org.kde.kirigami as Kirigami

// The open case with one or both buds in it. The buds are cut off at the rim,
// so their gauges run over the part that sticks out.
Item {
    id: scene

    required property bool leftIn
    required property bool rightIn
    required property int leftLevel
    required property int rightLevel
    required property int caseLevel      // 0 when unknown
    required property color leftColor
    required property color rightColor
    required property color caseColor

    readonly property real unit: width / 620
    readonly property real rimY: Math.round(height - 268 * unit)
    readonly property real podHeight: width * 0.57
    implicitHeight: Math.round(width * 0.8)

    // Inside of the lid
    Shape {
        width: 620
        height: 400
        preferredRendererType: Shape.CurveRenderer
        transform: Scale { xScale: scene.unit; yScale: scene.unit }
        ShapePath {
            strokeWidth: -1
            fillColor: Qt.alpha(Kirigami.Theme.textColor, 0.09)
            PathSvg {
                readonly property real rim: scene.unit > 0 ? scene.rimY / scene.unit - 8 : 0
                path: "M 22 " + rim + " L 22 150 C 22 56 80 2 176 2 L 444 2 C 540 2 598 56 598 150 L 598 " + rim + " Z"
            }
        }
    }

    component SeatedBud: Item {
        id: seat
        property alias level: bud.level
        property alias color: bud.fillColor
        property alias mirrored: bud.mirrored
        readonly property real shown: 0.572 // of the bud, down to the tip's lower edge
        width: bud.implicitWidth
        height: Math.round(scene.podHeight * shown)
        y: scene.rimY - height - Math.round(8 * scene.unit)
        clip: true
        PodGauge {
            id: bud
            kind: PodGauge.Kind.Bud
            height: scene.podHeight
            width: implicitWidth
            sunk: height > 0 ? 1 - seat.height / height : 0
            tipColor: Qt.alpha(fillColor, 0.72)
        }
    }
    SeatedBud {
        visible: scene.leftIn
        x: Math.round(scene.width / 2 - width - 6 * scene.unit)
        level: scene.leftLevel
        color: scene.leftColor
    }
    SeatedBud {
        visible: scene.rightIn
        x: Math.round(scene.width / 2 + 6 * scene.unit)
        mirrored: true
        level: scene.rightLevel
        color: scene.rightColor
    }

    PodGauge {
        kind: PodGauge.Kind.OpenCase
        y: scene.rimY
        height: scene.height - scene.rimY
        width: scene.width
        level: scene.caseLevel
        fillColor: scene.caseColor
    }
}
