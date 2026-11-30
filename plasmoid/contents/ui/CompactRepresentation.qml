// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import org.kde.kirigami as Kirigami
import org.kde.plasma.plasmoid

Item {
    id: root
    // Parent PlasmoidItem is passed in from main.qml. We toggle `expanded`
    // on that object to show/hide the popup. The `Plasmoid` attached
    // property's `expanded` is effectively read-only in Plasma 6 — the
    // writable one lives on the PlasmoidItem itself. This is how KDE's
    // own kdeconnect plasmoid does it.
    required property PlasmoidItem plasmoidItem
    required property var backend

    // Battery level of the emptiest bud (or the headset), shown as a thin
    // bar under the icon. A text badge on a ~22 px tray icon covers the
    // headphones; exact numbers are in the tooltip and the popup.
    readonly property bool showBar: backend && backend.connected && backend.minBattery > 0
    readonly property int level: backend ? Math.max(0, Math.min(backend.minBattery, 100)) : 0
    readonly property real barHeight: Math.max(2, Math.round(Math.min(width, height) / 11))
    readonly property color barColor: {
        if (backend && backend.minCharging)
            return Kirigami.Theme.positiveTextColor;
        if (level <= 15)
            return Kirigami.Theme.negativeTextColor;
        if (level <= 30)
            return Kirigami.Theme.neutralTextColor;
        return Kirigami.Theme.positiveTextColor;
    }

    Accessible.name: root.plasmoidItem.toolTipMainText
    Accessible.description: root.plasmoidItem.toolTipSubText
    Accessible.role: Accessible.Button

    // Same size in every state (no jumping when AirPods connect). The bar
    // sits in the icon's bottom padding (Breeze tray icons keep ~3/22 of
    // the height free), so it does not cover the headphones.
    Kirigami.Icon {
        id: icon
        anchors.fill: parent
        source: "audio-headphones"
    }

    Rectangle {
        id: track
        visible: root.showBar
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.round(Math.min(root.width, root.height) * 0.7)
        height: root.barHeight
        radius: height / 2
        color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g,
                       Kirigami.Theme.textColor.b, 0.25)

        Rectangle {
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: Math.max(parent.height, Math.round(parent.width * root.level / 100))
            radius: height / 2
            color: root.barColor
        }
    }

    MouseArea {
        anchors.fill: parent
        onClicked: root.plasmoidItem.expanded = !root.plasmoidItem.expanded
    }
}
