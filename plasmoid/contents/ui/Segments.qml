// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Templates as T
import org.kde.plasma.components as PC3
import org.kde.kirigami as Kirigami

// Exclusive choice with a pill that slides to the selected option.
//
// `current` is what the device reports. A click only emits chosen() and moves
// the pill ahead of the device (`pending`); if the device does not follow
// within a few seconds, the pill slides back. Nothing is ever sent in response
// to `current` changing, so a backend update cannot echo a command.
FocusScope {
    id: seg
    property int gu: Kirigami.Units.gridUnit

    required property string label  // for screen readers
    required property var options   // [{ text: string, name?: string, glyph?: string }]
    required property int current
    // A quiet neutral pill by default; the main control passes a solid one.
    property color pillColor: Qt.alpha(Kirigami.Theme.textColor, 0.16)
    property color pillInk: Kirigami.Theme.textColor
    readonly property bool hasGlyphs: options.length > 0 && !!options[0].glyph
    readonly property int shown: pending >= 0 ? pending : current

    signal chosen(int index)

    property int pending: -1
    onCurrentChanged: if (current === pending) pending = -1

    function choose(index) {
        if (index < 0 || index >= options.length || index === shown)
            return;
        pending = index === current ? -1 : index;
        revert.restart();
        chosen(index);
    }

    Timer {
        id: revert
        interval: 4000
        onTriggered: seg.pending = -1
    }

    readonly property real inset: 3
    readonly property real cell: (width - inset * 2) / Math.max(1, options.length)

    implicitHeight: hasGlyphs ? Math.round(seg.gu * 3.2)
                              : Math.round(seg.gu * 1.7)
    implicitWidth: options.length * seg.gu * (hasGlyphs ? 4.5 : 3)

    readonly property bool mirrored: LayoutMirroring.enabled

    activeFocusOnTab: true
    Keys.onLeftPressed: choose(shown + (mirrored ? 1 : -1))
    Keys.onRightPressed: choose(shown + (mirrored ? -1 : 1))

    Accessible.role: Accessible.Grouping
    Accessible.name: {
        const option = options[shown];
        return option ? i18nc("a setting and its current value, for screen readers", "%1: %2",
                              label, option.name || option.text)
                      : label;
    }

    Rectangle {
        anchors.fill: parent
        radius: seg.hasGlyphs ? seg.gu * 0.8 : height / 2
        color: Qt.alpha(Kirigami.Theme.textColor, 0.07)
        border.width: seg.activeFocus ? 2 : 0
        border.color: Kirigami.Theme.focusColor
    }

    Rectangle {
        id: pill
        // The index is animated, not x: resizing the popup must not animate.
        property real position: seg.shown
        Behavior on position {
            NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
        }
        visible: seg.shown >= 0
        // The buttons are in a Row, which mirrors itself.
        x: seg.inset + (seg.mirrored ? seg.options.length - 1 - position : position) * seg.cell
        y: seg.inset
        width: seg.cell
        height: parent.height - seg.inset * 2
        radius: seg.hasGlyphs ? seg.gu * 0.8 - seg.inset : height / 2
        color: seg.pillColor
    }

    Row {
        x: seg.inset
        y: seg.inset

        Repeater {
            model: seg.options

            T.AbstractButton {
                id: button
                required property int index
                required property var modelData
                readonly property bool selected: seg.shown === index
                readonly property color ink: selected ? seg.pillInk : Kirigami.Theme.textColor

                width: seg.cell
                height: seg.height - seg.inset * 2
                hoverEnabled: true
                focusPolicy: Qt.NoFocus // the whole control is one tab stop
                checkable: true
                checked: selected
                onClicked: {
                    seg.choose(index);
                    checked = Qt.binding(() => selected); // a click toggles it
                }

                Accessible.role: Accessible.RadioButton
                Accessible.name: modelData.name || modelData.text
                Accessible.onToggleAction: click()

                PC3.ToolTip.text: modelData.name || ""
                PC3.ToolTip.visible: hovered && !!modelData.name
                PC3.ToolTip.delay: Kirigami.Units.toolTipDelay

                Rectangle {
                    anchors.fill: parent
                    radius: pill.radius
                    visible: !button.selected && (button.hovered || button.down)
                    color: Qt.alpha(Kirigami.Theme.textColor, button.down ? 0.12 : 0.06)
                }

                Column {
                    anchors.centerIn: parent
                    spacing: Kirigami.Units.smallSpacing / 2

                    NoiseGlyph {
                        visible: seg.hasGlyphs
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: Math.round(seg.gu * 1.4)
                        height: width
                        mode: button.modelData.glyph || ""
                        color: button.ink
                    }
                    PC3.Label {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: Math.min(implicitWidth, button.width - Kirigami.Units.smallSpacing)
                        text: button.modelData.text
                        elide: Text.ElideRight
                        color: button.ink
                        font: Kirigami.Theme.smallFont
                    }
                }
            }
        }
    }
}
