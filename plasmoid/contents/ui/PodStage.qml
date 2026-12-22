// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import org.kde.kirigami as Kirigami

// The two buds with the case between them (or one headset), each drawn as its
// own battery gauge with the exact number underneath.
Item {
    id: stage

    required property var backend
    required property bool live       // levels are known
    required property bool fresh      // and current: ear and charging state still hold
    required property color ink
    required property var levelColor  // function(level) -> color

    required property int gu
    readonly property bool headset: live && backend.headsetAvailable && !backend.leftAvailable
                                    && !backend.rightAvailable
    // Outlined: neither connected here nor in the case, the levels were only
    // overheard. In the case they look the same with and without a connection.
    readonly property bool hollow: live && !backend.connected
    readonly property bool leftIn: live && !headset && backend.leftInCase
    readonly property bool rightIn: live && !headset && backend.rightInCase
    readonly property bool caseOpen: leftIn || rightIn
    readonly property bool caseShown: live && (backend.caseAvailable || caseOpen)

    readonly property real textHeight: gu * 3
    readonly property real podHeight: Math.round(Math.max(gu * 4.5, Math.min(gu * 7,
        height - (live ? textHeight : 0) - gu * 1.5)))
    readonly property real floorY: Math.round((height + podHeight - (live ? textHeight : 0)) / 2)

    // Distance of each bud from the middle; they close ranks without the case.
    readonly property real spread: Math.min(podHeight * (caseShown ? 1.12 : 0.72),
                                            width / 2 - gu * 0.9 - podHeight * 0.41)
    // The number of a bud in the case stays next to the case.
    readonly property real spreadIn: Math.max(podHeight * 0.72, gu * 4.6)
    // With one bud in the case the picture is lopsided, so it moves over.
    readonly property int shift: leftIn === rightIn ? 0
        : Math.round((spread + podHeight * 0.41 - spreadIn - gu * 1.6) / 2) * (rightIn ? 1 : -1)
    readonly property real sceneWidth: Math.round(Math.min(podHeight * 1.2, leftIn && rightIn
        ? width - gu * 2 : (spread - podHeight * 0.41 - gu * 0.3) * 2))

    // Things move only when the state changes, not while the popup gets its size.
    property bool settled: false
    onWidthChanged: { settled = false; settle.restart(); }
    Timer { id: settle; interval: 250; onTriggered: stage.settled = true }

    component Pod: Item {
        id: pod
        required property int kind
        required property string caption
        required property int level
        required property bool available
        required property bool charging
        property bool worn: true
        property bool inCase: false
        property alias mirrored: gauge.mirrored
        property alias lineWidth: gauge.lineWidth
        property real gaugeHeight: stage.podHeight
        readonly property bool chargingNow: charging && stage.fresh
        // Being charged is no reason for an alarm, however low the level is.
        readonly property color inkColor: chargingNow ? stage.ink : stage.levelColor(level)

        width: gauge.width
        y: 0
        height: stage.height

        PodGauge {
            id: gauge
            kind: pod.kind
            height: Math.round(pod.gaugeHeight)
            width: implicitWidth
            // A bud lying around, neither worn nor charging, sits lower and
            // steps back.
            y: stage.floorY - height + (pod.worn ? 0 : Math.round(stage.gu * 0.35))
            opacity: pod.inCase ? 0 : pod.worn ? 1 : 0.6
            visible: opacity > 0
            hollow: stage.hollow
            level: stage.live && pod.available ? pod.level : 0
            fillColor: pod.inkColor
            tipColor: Qt.alpha(pod.inkColor, 0.72)

            Behavior on y { enabled: stage.settled; NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic } }
            Behavior on opacity { NumberAnimation { duration: Kirigami.Units.longDuration } }
        }

        BatteryReading {
            size: stage.gu * 1.35
            anchors.horizontalCenter: parent.horizontalCenter
            y: stage.floorY + Kirigami.Units.largeSpacing
            visible: stage.live && pod.available
            caption: pod.caption
            level: pod.level
            charging: pod.chargingNow
            color: pod.inkColor
        }
    }

    Pod {
        visible: !stage.headset
        x: Math.round(stage.width / 2 + stage.shift - (inCase ? stage.spreadIn : stage.spread) - width / 2)
        Behavior on x { enabled: stage.settled; NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic } }
        inCase: stage.leftIn
        kind: PodGauge.Kind.Bud
        caption: i18n("Left")
        level: stage.backend.leftLevel
        available: stage.backend.leftAvailable
        charging: stage.backend.leftCharging
        worn: !stage.live || !stage.fresh || stage.backend.leftInEar || chargingNow
    }
    Pod {
        visible: stage.caseShown
        x: Math.round((stage.width - width) / 2) + stage.shift
        kind: PodGauge.Kind.Case
        gaugeHeight: stage.podHeight * 0.42
        inCase: stage.caseOpen // drawn by the scene below
        lineWidth: 9
        caption: i18n("Case")
        level: stage.backend.caseLevel
        available: stage.backend.caseAvailable
        charging: stage.backend.caseCharging
    }
    Pod {
        visible: !stage.headset
        x: Math.round(stage.width / 2 + stage.shift + (inCase ? stage.spreadIn : stage.spread) - width / 2)
        Behavior on x { enabled: stage.settled; NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic } }
        inCase: stage.rightIn
        kind: PodGauge.Kind.Bud
        mirrored: true
        caption: i18n("Right")
        level: stage.backend.rightLevel
        available: stage.backend.rightAvailable
        charging: stage.backend.rightCharging
        worn: !stage.live || !stage.fresh || stage.backend.rightInEar || chargingNow
    }
    CaseScene {
        id: scene
        width: stage.sceneWidth
        height: implicitHeight
        x: Math.round((stage.width - width) / 2) + stage.shift
        y: stage.floorY - height
        opacity: stage.caseOpen ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Kirigami.Units.longDuration } }

        function shade(level, charging) { return charging && stage.fresh ? stage.ink : stage.levelColor(level); }
        leftIn: stage.leftIn
        rightIn: stage.rightIn
        leftLevel: stage.backend.leftAvailable ? stage.backend.leftLevel : 0
        rightLevel: stage.backend.rightAvailable ? stage.backend.rightLevel : 0
        caseLevel: stage.backend.caseAvailable ? stage.backend.caseLevel : 0
        leftColor: shade(leftLevel, stage.backend.leftCharging)
        rightColor: shade(rightLevel, stage.backend.rightCharging)
        caseColor: shade(caseLevel, stage.backend.caseCharging)
    }
    Pod {
        visible: stage.headset
        x: Math.round((stage.width - width) / 2)
        kind: PodGauge.Kind.Headset
        caption: i18n("Battery")
        level: stage.backend.headsetLevel
        available: stage.backend.headsetAvailable
        charging: stage.backend.headsetCharging
    }
}
