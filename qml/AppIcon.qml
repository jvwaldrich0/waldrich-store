// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The icon that the source gives, or the one of the desktop's theme, or the first letter.
Item {
    id: icon
    property var app: ({})
    property int size: 48
    readonly property string letter: (app?.name ?? "").trim().charAt(0).toUpperCase()
    width: size
    height: size
    Rectangle {
        id: tile
        anchors.fill: parent
        visible: first.status !== Image.Ready && second.status !== Image.Ready
        radius: icon.size * 0.26
        // always the same color for the same name
        readonly property bool plain: icon.app?.kind === "package"
        readonly property real hue: plain ? 0.6 : [...(icon.app?.name ?? "")].reduce((sum, c) => (sum * 31 + c.charCodeAt(0)) % 360, 7) / 360
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.hsla(tile.hue, tile.plain ? 0.1 : 0.42, Theme.dark ? 0.46 : 0.66, 1) }
            GradientStop { position: 1; color: Qt.hsla(tile.hue, tile.plain ? 0.12 : 0.46, Theme.dark ? 0.34 : 0.54, 1) }
        }
        Glyph { anchors.centerIn: parent; visible: tile.plain; size: icon.size * 0.5; name: "box"; color: "#ffffff" }
        Text { anchors.centerIn: parent; visible: !tile.plain; text: icon.letter; textFormat: Text.PlainText; color: "#ffffff"; font { pixelSize: icon.size * 0.46; weight: Font.DemiBold } }
    }
    Image { id: first; anchors.fill: parent; asynchronous: true; mipmap: true; fillMode: Image.PreserveAspectFit; sourceSize: Qt.size(icon.size * Screen.devicePixelRatio, icon.size * Screen.devicePixelRatio); source: icon.app?.icon ?? "" }
    Image { id: second; anchors.fill: parent; visible: first.status !== Image.Ready; fillMode: Image.PreserveAspectFit; sourceSize: first.sourceSize; source: icon.app?.theme && (!icon.app?.icon || first.status === Image.Error) ? "image://theme/" + encodeURIComponent(icon.app.theme) : "" }
}
