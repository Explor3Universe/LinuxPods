// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.plasma.components as PlasmaComponents3
import org.kde.kirigami as Kirigami

// Standard toggle row: label + switch, native Plasma styling.
RowLayout {
    id: featureRow

    required property string text
    required property bool checked

    signal toggled(bool checked)

    Layout.fillWidth: true
    Layout.topMargin: Kirigami.Units.smallSpacing
    Layout.bottomMargin: Kirigami.Units.smallSpacing
    spacing: Kirigami.Units.smallSpacing

    PlasmaComponents3.Label {
        Layout.fillWidth: true
        text: featureRow.text
        elide: Text.ElideRight
    }

    PlasmaComponents3.Switch {
        id: toggle
        checked: featureRow.checked
        Accessible.name: featureRow.text
        onToggled: {
            featureRow.toggled(checked);
            resync.restart();
        }
    }

    // If the daemon did not apply the change (AirPods busy, write failed),
    // the backend value never changes and the switch would stay wrong.
    // Re-bind it to the real state after the next polls.
    Timer {
        id: resync
        interval: 4000
        onTriggered: {
            if (toggle.checked !== featureRow.checked)
                toggle.checked = Qt.binding(() => featureRow.checked);
        }
    }
}
