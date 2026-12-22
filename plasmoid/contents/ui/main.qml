// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.kirigami as Kirigami

PlasmoidItem {
    id: root

    property alias backend: _backend
    DbusBackend { id: _backend }

    Plasmoid.status: _backend.connected
        ? PlasmaCore.Types.ActiveStatus
        : PlasmaCore.Types.PassiveStatus

    Plasmoid.icon: "audio-headphones"

    // Pods, numbers and controls share one ink. As a battery runs low the ink
    // turns orange and then red, fading over a few percent on the way.
    readonly property bool dark: Kirigami.ColorUtils.brightnessForColor(Kirigami.Theme.backgroundColor)
                                 === Kirigami.ColorUtils.Dark
    readonly property color ink: dark ? Qt.tint(Kirigami.Theme.textColor, Qt.rgba(1, 1, 1, 0.7))
                                      : Kirigami.Theme.textColor
    // Plain RGB: Kirigami's interpolation walks the hue circle, which leads
    // from red to orange by way of blue.
    function mix(a, b, t) {
        return Qt.rgba(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1);
    }
    function levelColor(level) {
        const low = Kirigami.Theme.neutralTextColor;
        const empty = Kirigami.Theme.negativeTextColor;
        if (level >= 40) return ink;
        // On light themes the halfway tones between black and orange are brown.
        if (level > 30) return dark ? mix(low, ink, (level - 30) / 10) : ink;
        if (level >= 20) return low;
        if (level > 12) return mix(empty, low, (level - 12) / 8);
        return empty;
    }

    toolTipMainText: _backend.deviceName || i18n("LinuxPods")
    toolTipSubText: {
        if (!_backend.available)
            return i18n("Daemon not running");
        if (!_backend.connected && !_backend.fresh)
            return i18n("AirPods disconnected");
        let levels = _backend.connected ? i18n("Connected") : "";
        if (_backend.leftAvailable && _backend.rightAvailable)
            levels = i18n("L: %1%   R: %2%", _backend.leftLevel, _backend.rightLevel);
        else if (_backend.headsetAvailable)
            levels = i18n("Battery: %1%", _backend.headsetLevel);
        if (_backend.connected)
            return levels;
        return levels ? levels + "\n" + i18n("Not connected") : i18n("AirPods disconnected");
    }

    // Battery is shown as a bar under the icon (see CompactRepresentation),
    // not as a text badge.
    compactRepresentation: CompactRepresentation {
        plasmoidItem: root
        backend: _backend
        levelColor: root.levelColor
    }
    fullRepresentation: FullRepresentation {
        backend: _backend
        ink: root.ink
        levelColor: root.levelColor
    }
    // NO preferredRepresentation — system tray requires it unset
    // to handle click-to-expand
}
