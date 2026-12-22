// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.plasma.components as PC3
import org.kde.kirigami as Kirigami

Item {
    id: fullRep

    required property var backend
    readonly property var b: backend

    readonly property bool connected: b.available && b.connected
    // Everything is measured in this unit, so the popup grows with the font.
    readonly property int gu: Math.max(Kirigami.Units.gridUnit, Math.round(fontMetrics.height))
    FontMetrics { id: fontMetrics; font: Kirigami.Theme.defaultFont }

    // One ink for everything: near white on dark themes, near black on light
    // ones. Colour is kept for a battery that is running low.
    required property color ink
    readonly property color paper: Kirigami.Theme.backgroundColor

    Layout.minimumWidth: gu * 18
    Layout.minimumHeight: gu * 20
    Layout.preferredWidth: gu * 22
    Layout.preferredHeight: gu * 24
    Layout.maximumWidth: gu * 32
    Layout.maximumHeight: gu * 34

    required property var levelColor // function(level) -> color

    readonly property string statusText: {
        if (!b.available)
            return i18n("The LinuxPods service is not running");
        const inCase = !stage.headset && b.leftInCase && b.rightInCase;
        if (b.background && b.age >= 2) {
            const age = b.age < 60 ? i18n("updated %1 min ago", b.age)
                      : b.age < 48 * 60 ? i18n("updated %1 h ago", Math.floor(b.age / 60))
                      : i18n("updated %1 days ago", Math.floor(b.age / 1440));
            return inCase ? i18n("In the case, %1", age) : i18n("Not connected, %1", age);
        }
        if (b.background && inCase)
            return i18n("In the case, not connected");
        if (!b.connected)
            return i18n("Not connected");
        if (stage.headset)
            return i18n("Connected");
        if (inCase)
            return i18n("In the case");
        if (b.leftInEar && b.rightInEar)
            return i18n("Both in ear");
        if (b.leftInEar)
            return i18n("Left in ear");
        if (b.rightInEar)
            return i18n("Right in ear");
        return i18n("Connected");
    }

    // Scrolls only if the popup is made smaller than its content.
    PC3.ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth
        contentHeight: Math.max(content.implicitHeight + content.margin * 2, fullRep.height)
        PC3.ScrollBar.horizontal.policy: PC3.ScrollBar.AlwaysOff

        ColumnLayout {
            id: content
            readonly property int margin: Math.round(fullRep.gu * 0.6)
            x: margin
            y: margin
            width: scroll.availableWidth - margin * 2
            height: scroll.contentHeight - margin * 2
            spacing: 0

            // ── Name and state ──────────────────────────────────────
            PC3.Label {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.smallSpacing
                horizontalAlignment: Text.AlignHCenter
                text: fullRep.b.deviceName || i18n("AirPods")
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: fullRep.ink
                font.pixelSize: Math.round(fullRep.gu * 0.95)
                font.weight: Font.DemiBold
            }
            PC3.Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: fullRep.statusText
                elide: Text.ElideRight
                font: Kirigami.Theme.smallFont
                opacity: 0.65
            }

            // ── Pods ────────────────────────────────────────────────
            // Takes all spare height, so the controls below stay put and the
            // popup never changes size.
            PodStage {
                id: stage
                gu: fullRep.gu
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: fullRep.gu * 8
                backend: fullRep.b
                live: fullRep.connected || fullRep.b.background
                fresh: fullRep.b.fresh
                ink: fullRep.ink
                levelColor: fullRep.levelColor
            }

            PC3.Label {
                Layout.fillWidth: true
                Layout.bottomMargin: Kirigami.Units.largeSpacing
                visible: !fullRep.connected && !fullRep.b.background
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: fullRep.b.available
                    ? i18n("Connect them once in the Bluetooth settings. After that the battery is shown even while they play from a phone.")
                    : i18n("Start it with: systemctl --user start linuxpods-daemon")
                opacity: 0.8
            }

            // ── Noise control ───────────────────────────────────────
            Segments {
                gu: fullRep.gu
                label: i18n("Noise control")
                Layout.fillWidth: true
                visible: fullRep.connected
                pillColor: fullRep.ink
                pillInk: fullRep.paper
                current: fullRep.b.noiseMode
                options: [
                    { glyph: "off", text: i18n("Off"), name: i18n("Noise control off") },
                    { glyph: "anc", text: i18n("ANC"), name: i18n("Active noise cancellation") },
                    { glyph: "transparency", text: i18n("Transparency"), name: "" },
                    { glyph: "adaptive", text: i18n("Adaptive"), name: "" }
                ]
                onChosen: (index) => fullRep.b.setNoise(index)
            }

            // Adaptive strength slides out from under the modes.
            Item {
                readonly property bool open: fullRep.connected && fullRep.b.noiseMode === 3
                Layout.fillWidth: true
                Layout.preferredHeight: open ? adaptiveRow.implicitHeight + Kirigami.Units.largeSpacing : 0
                visible: Layout.preferredHeight > 0
                enabled: open
                clip: true
                Behavior on Layout.preferredHeight {
                    NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
                }

                RowLayout {
                    id: adaptiveRow
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.leftMargin: Kirigami.Units.smallSpacing
                    anchors.rightMargin: Kirigami.Units.smallSpacing
                    spacing: Kirigami.Units.largeSpacing

                    PC3.Label { text: i18n("Adaptive level") }
                    LevelSlider {
                        gu: fullRep.gu
                        id: adaptive
                        Layout.fillWidth: true
                        ink: fullRep.ink
                        value: fullRep.b.adaptiveLevel
                        Accessible.name: i18n("Adaptive level")
                        onPressedChanged: if (!pressed) commit()
                        // Keyboard and wheel changes do not press the slider.
                        onMoved: if (!pressed) debounce.restart()

                        // The daemon takes an integer.
                        function commit() {
                            debounce.stop();
                            const level = Math.round(value);
                            if (level !== fullRep.b.adaptiveLevel)
                                fullRep.b.setAdaptive(level);
                        }
                        Timer {
                            id: debounce
                            interval: 400
                            onTriggered: adaptive.commit()
                        }
                    }
                    PC3.Label {
                        Layout.preferredWidth: fullRep.gu * 2
                        horizontalAlignment: Text.AlignRight
                        text: Math.round(adaptive.value) + "%"
                        font.features: { "tnum": 1 }
                    }
                }
            }

            // ── Settings ────────────────────────────────────────────
            Item {
                Layout.preferredHeight: Kirigami.Units.largeSpacing
                visible: fullRep.connected
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.smallSpacing
                Layout.rightMargin: Kirigami.Units.smallSpacing
                Layout.preferredHeight: fullRep.gu * 2
                visible: fullRep.connected && !stage.headset

                PC3.Label {
                    id: oneBudLabel
                    Layout.fillWidth: true
                    text: i18n("ANC with one bud")
                    elide: Text.ElideRight
                }
                Toggle {
                    gu: fullRep.gu
                    id: oneBud
                    ink: fullRep.ink
                    paper: fullRep.paper
                    checked: fullRep.b.oneBudANC
                    Accessible.name: oneBudLabel.text
                    onToggled: {
                        fullRep.b.set1Bud(checked);
                        oneBudResync.restart();
                    }
                    // If the daemon could not apply it, show the real state.
                    Timer {
                        id: oneBudResync
                        interval: 4000
                        onTriggered: oneBud.checked = Qt.binding(() => fullRep.b.oneBudANC)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.smallSpacing
                Layout.rightMargin: Kirigami.Units.smallSpacing
                Layout.preferredHeight: fullRep.gu * 2
                visible: fullRep.b.available
                spacing: Kirigami.Units.largeSpacing

                PC3.Label {
                    id: pauseLabel
                    Layout.fillWidth: true
                    text: i18n("Pause when removed")
                    elide: Text.ElideRight
                }
                Segments {
                    gu: fullRep.gu
                    label: pauseLabel.text
                    current: fullRep.b.earBehavior
                    options: [
                        { text: i18n("One"), name: i18n("Pause when one bud is removed") },
                        { text: i18n("Both"), name: i18n("Pause when both buds are removed") },
                        { text: i18n("Never"), name: i18n("Never pause") }
                    ]
                    onChosen: (index) => fullRep.b.setEarBeh(index)
                }
            }
        }
    }
}
