// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Shapes
import org.kde.kirigami as Kirigami

// A flat silhouette (bud, case or headset) that is its own battery gauge:
// the outline is drawn dim once, and once more in full colour, cut off at the
// charge level. Both copies are static vector geometry and the cut is a plain
// scissor rectangle, so nothing here needs an offscreen buffer.
Item {
    id: gauge

    enum Kind { Bud, Case, Headset, OpenCase }

    required property int kind
    required property int level        // 0-100, or -1 when unknown
    required property color fillColor
    property color tipColor: fillColor // silicone tips of a bud
    property bool mirrored: false
    property bool hollow: false       // outlined instead of dimmed where empty: not connected here
    property real lineWidth: box.height / 90 // of the outline, in drawing units
    property real sunk: 0             // share of the height hidden at the bottom

    // Drawings are made in these units and scaled to the item's height.
    readonly property size box: kind === PodGauge.Kind.Bud ? Qt.size(796, 980)
                              : kind === PodGauge.Kind.Case ? Qt.size(620, 470)
                              : kind === PodGauge.Kind.OpenCase ? Qt.size(620, 268)
                              : Qt.size(900, 980)
    readonly property real unit: height / box.height

    implicitWidth: Math.round(height * box.width / box.height)

    property real shownLevel: Math.max(0, Math.min(level, 100))
    Behavior on shownLevel {
        NumberAnimation { duration: Kirigami.Units.veryLongDuration; easing.type: Easing.OutCubic }
    }
    Behavior on fillColor { ColorAnimation { duration: Kirigami.Units.longDuration } }
    Behavior on tipColor { ColorAnimation { duration: Kirigami.Units.longDuration } }

    readonly property string bodyPath: [
        // Bud: head and stem, with the vent and the sensor cut out
        "M 226 146 C 276 58 366 2 480 2 C 652 2 793 126 793 285 C 793 345 775 395 755 445"
        + " C 735 495 723 527 728 595 L 771 905 C 777 948 736 977 680 977"
        + " C 622 977 584 950 578 905 L 543 670 C 532 618 498 594 430 590"
        + " C 376 584 330 566 296 542 C 336 486 357 420 354 350 C 350 258 302 180 226 146 Z"
        + " M 452 55 C 478 26 630 60 660 118 C 668 140 640 144 606 136 C 540 122 432 86 452 55 Z"
        + " M 411 416 C 418 384 494 364 500 392 C 504 420 418 446 411 416 Z",
        // Case: body below the lid
        "M 2 200 L 618 200 L 618 300 C 618 412 552 468 446 468 L 174 468 C 68 468 2 412 2 300 Z"
        + " M 330 262 A 20 20 0 1 0 290 262 A 20 20 0 1 0 330 262 Z",
        // Headset: band and ear cups
        "M 96 520 L 96 420 C 96 190 250 40 450 40 C 650 40 804 190 804 420 L 804 520 L 738 520"
        + " L 738 420 C 738 230 618 106 450 106 C 282 106 162 230 162 420 L 162 520 Z",
        // Open case: the body alone
        "M 2 2 L 618 2 L 618 100 C 618 212 552 266 446 266 L 174 266 C 68 266 2 212 2 100 Z"
        + " M 330 62 A 20 20 0 1 0 290 62 A 20 20 0 1 0 330 62 Z"
    ][kind]

    readonly property string tipPath: [
        "M 2 352 C 2 236 72 146 164 146 C 258 146 332 240 332 352 C 332 468 268 558 180 558"
        + " C 82 558 2 468 2 352 Z M 24 366 C 24 424 46 462 74 462 C 100 462 116 424 112 366"
        + " C 108 310 88 270 62 270 C 38 270 24 310 24 366 Z",
        "M 2 164 C 2 58 68 2 174 2 L 446 2 C 552 2 618 58 618 164 Z",
        "M 130 556 L 170 556 C 226 556 262 596 262 656 L 262 860 C 262 926 226 966 170 966"
        + " L 130 966 C 60 966 10 910 10 830 L 10 692 C 10 612 60 556 130 556 Z"
        + " M 770 556 L 730 556 C 674 556 638 596 638 656 L 638 860 C 638 926 674 966 730 966"
        + " L 770 966 C 840 966 890 910 890 830 L 890 692 C 890 612 840 556 770 556 Z",
        ""
    ][kind]

    component Silhouette: Shape {
        id: shape
        property color bodyColor
        property color detailColor
        property color lineColor: "transparent"
        property real lineWidth: -1
        width: gauge.box.width
        height: gauge.box.height
        preferredRendererType: Shape.CurveRenderer
        transform: Scale {
            origin.x: 0
            xScale: gauge.unit
            yScale: gauge.unit
        }
        ShapePath {
            strokeWidth: shape.lineWidth
            strokeColor: shape.lineColor
            fillColor: shape.bodyColor
            fillRule: ShapePath.OddEvenFill
            PathSvg { path: gauge.bodyPath }
        }
        ShapePath {
            strokeWidth: shape.lineWidth
            strokeColor: shape.lineColor
            fillColor: shape.detailColor
            fillRule: ShapePath.OddEvenFill
            PathSvg { path: gauge.tipPath }
        }
    }

    Item {
        anchors.fill: parent
        transform: Scale {
            origin.x: gauge.width / 2
            xScale: gauge.mirrored ? -1 : 1
        }

        Silhouette {
            readonly property color dim: Qt.alpha(Kirigami.Theme.textColor, gauge.hollow ? 0 : 0.16)
            bodyColor: dim
            detailColor: dim
        }
        // The outline is a shape of its own and as wide as the drawing says:
        // the curve renderer loses shapes whose stroke width changes.
        Silhouette {
            visible: gauge.hollow
            bodyColor: "transparent"
            detailColor: "transparent"
            lineColor: gauge.fillColor
            lineWidth: gauge.lineWidth
        }

        Item {
            id: filled
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: Math.round(parent.height * (gauge.sunk + (1 - gauge.sunk) * gauge.shownLevel / 100))
            visible: gauge.shownLevel > 0
            clip: true

            Silhouette {
                y: filled.height - gauge.height
                bodyColor: gauge.fillColor
                detailColor: gauge.kind === PodGauge.Kind.Bud ? gauge.tipColor : gauge.fillColor
            }
        }
    }
}
