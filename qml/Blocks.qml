// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Text that somebody else wrote: lines of plain text, and nothing in it is a link, a picture or a command.
Column {
    id: blocks
    property var lines: []
    property int most: 0 // 0: all of them
    readonly property bool cut: most > 0 && lines.length > most
    spacing: 8
    Repeater {
        model: blocks.most > 0 ? blocks.lines.slice(0, blocks.most) : blocks.lines
        Item {
            id: line
            required property var modelData
            readonly property bool dot: modelData.kind === "li"
            width: blocks.width
            height: words.height
            Text { textFormat: Text.PlainText; visible: line.dot; x: 4; text: "•"; color: Theme.dim; font.pixelSize: Theme.px(13) }
            Rectangle { visible: line.modelData.kind === "code"; anchors { fill: words; margins: -6 } radius: 8; color: Theme.field; border.color: Theme.edge }
            Text { id: words; x: line.dot ? Theme.px(18) : line.modelData.kind === "code" ? 6 : 0; width: parent.width - x * (line.dot ? 1 : 2); wrapMode: Text.Wrap; lineHeight: 1.18; text: line.modelData.text; textFormat: Text.PlainText; color: Theme.text; font { pixelSize: Theme.px(13); family: line.modelData.kind === "code" ? "monospace" : Qt.application.font.family } }
        }
    }
}
