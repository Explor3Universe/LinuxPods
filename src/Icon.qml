// SPDX-License-Identifier: GPL-3.0-or-later

// Icon.qml
import QtQuick 2.15

// The SF Symbols font this used to load is not shipped (non-free), so the
// icon text is rendered with the default font.
Text {
    property string icon: ""
    text: icon
}