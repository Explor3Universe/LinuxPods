// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Shapes

// Noise control icons built from one idea: the dot is the listener, a thick
// bracket is a wall, thin arcs are sound coming through.
Shape {
    id: glyph

    required property string mode
    required property color color

    readonly property real unit: width / 24
    readonly property var walls: ({
        anc: "M 7.6 5.2 A 8.2 8.2 0 0 0 7.6 18.8 M 16.4 5.2 A 8.2 8.2 0 0 1 16.4 18.8",
        adaptive: "M 7.6 5.2 A 8.2 8.2 0 0 0 7.6 18.8"
    })
    readonly property var waves: ({
        transparency: "M 7.4 8.6 A 5.7 5.7 0 0 0 7.4 15.4 M 4.2 6 A 9.8 9.8 0 0 0 4.2 18"
                    + " M 16.6 8.6 A 5.7 5.7 0 0 1 16.6 15.4 M 19.8 6 A 9.8 9.8 0 0 1 19.8 18",
        adaptive: "M 16.6 8.6 A 5.7 5.7 0 0 1 16.6 15.4 M 19.8 6 A 9.8 9.8 0 0 1 19.8 18"
    })

    preferredRendererType: Shape.CurveRenderer

    // Listener: solid while noise control works, hollow when it is off.
    ShapePath {
        strokeWidth: 1.6 * glyph.unit
        strokeColor: glyph.color
        fillColor: glyph.mode === "off" ? "transparent" : glyph.color
        scale: Qt.size(glyph.unit, glyph.unit)
        PathSvg { path: (glyph.mode === "off" ? "M 16.2 12 A 4.2 4.2 0 1 0 7.8 12 A 4.2 4.2 0 1 0 16.2 12 Z"
                                                  : "M 14 12 A 2 2 0 1 0 10 12 A 2 2 0 1 0 14 12 Z") }
    }
    ShapePath {
        strokeWidth: 2.6 * glyph.unit
        strokeColor: glyph.color
        fillColor: "transparent"
        capStyle: ShapePath.RoundCap
        scale: Qt.size(glyph.unit, glyph.unit)
        PathSvg { path: glyph.walls[glyph.mode] || "" }
    }
    ShapePath {
        strokeWidth: 1.4 * glyph.unit
        strokeColor: glyph.color
        fillColor: "transparent"
        capStyle: ShapePath.RoundCap
        scale: Qt.size(glyph.unit, glyph.unit)
        PathSvg { path: glyph.waves[glyph.mode] || "" }
    }
}
