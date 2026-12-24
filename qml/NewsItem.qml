// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

Rectangle {
    id: item
    required property var app
    property var it: ({})
    property bool open: it.manual === true
    implicitHeight: column.height + 24
    radius: 14
    color: Theme.card
    border.color: it.manual ? Qt.alpha(Theme.warning, 0.5) : Theme.edge
    Glyph { x: 14; y: 13; size: 18; name: item.it.manual ? "warning" : "newspaper"; color: item.it.manual ? Theme.warning : Theme.dim }
    Column {
        id: column
        x: 42
        y: 12
        width: parent.width - 56
        spacing: 8
        Text { width: parent.width; wrapMode: Text.Wrap; text: item.it.title ?? ""; textFormat: Text.PlainText; color: Theme.text; font { pixelSize: 13; weight: Font.DemiBold } }
        Text { textFormat: Text.PlainText; width: parent.width; text: item.app.store.date(item.it.at ?? 0) + (item.it.manual ? " · " + qsTr("something may have to be done by hand") : ""); wrapMode: Text.Wrap; color: item.it.manual ? Theme.warning : Theme.dim; font.pixelSize: 11 }
        Blocks { visible: item.open; width: parent.width; lines: item.it.blocks ?? [] }
        Flow {
            width: parent.width
            spacing: 8
            PillButton { visible: !item.open; implicitHeight: 28; text: qsTr("Read"); onClicked: item.open = true }
            PillButton { visible: (item.it.link ?? "") !== ""; implicitHeight: 28; glyph: "open-in-new"; text: qsTr("In the browser"); onClicked: item.app.visit(item.it.link) }
        }
    }
}
