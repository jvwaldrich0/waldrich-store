// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Something that has to be known, with what can be done about it.
Rectangle {
    id: note
    property string glyph: "info"
    property color tint: Theme.accent
    property string title
    property string text
    property var actions: [] // [{ name, act, primary }]
    default property alias more: column.data
    implicitWidth: 200
    implicitHeight: column.height + 24
    radius: 14
    color: Qt.alpha(tint, Theme.dark ? 0.12 : 0.1)
    border.color: Qt.alpha(tint, 0.3)
    Accessible.role: Accessible.AlertMessage
    Accessible.name: title + ". " + text
    Glyph { x: 14; y: 13; size: Theme.px(18); name: note.glyph; color: note.tint }
    Column {
        id: column
        x: 24 + Theme.px(18)
        y: 12
        width: parent.width - x - 14
        spacing: 6
        Text { visible: text !== ""; width: parent.width; wrapMode: Text.Wrap; text: note.title; textFormat: Text.PlainText; color: Theme.text; font { pixelSize: Theme.px(13); weight: Font.DemiBold } }
        Text { visible: text !== ""; width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; text: note.text; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(12) }
        Flow {
            visible: note.actions.length > 0
            width: parent.width
            spacing: 8
            Repeater {
                model: note.actions
                PillButton { required property var modelData; implicitHeight: Theme.px(28); primary: modelData.primary === true; text: modelData.name; onClicked: modelData.act() }
            }
        }
    }
}
