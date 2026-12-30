// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The first page: apps that many know, what is new, and the categories.
Flickable {
    id: page
    required property var app
    readonly property var home: app.store.home
    readonly property int columns: Math.max(1, Math.floor(width / Theme.px(270)))
    contentHeight: all.height + 20
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    component Head: Text { textFormat: Text.PlainText; width: all.width; topPadding: 14; bottomPadding: 6; leftPadding: 6; elide: Text.ElideRight; color: Theme.text; font { pixelSize: Theme.px(16); weight: Font.DemiBold } }
    component Shelf: Grid {
        id: shelf
        property var apps: []
        property bool dates: false
        width: all.width
        columns: page.columns
        Repeater {
            model: shelf.apps
            AppCard {
                required property var modelData
                width: Math.floor(shelf.width / page.columns)
                app: modelData
                current: activeFocus
                activeFocusOnTab: true
                note: shelf.dates && modelData.released ? page.app.store.date(modelData.released) + " · " + modelData.summary : ""
                onClicked: page.app.open(modelData.key)
                Keys.onReturnPressed: clicked()
                Keys.onSpacePressed: clicked()
                onActiveFocusChanged: if (activeFocus) page.reveal(this)
            }
        }
    }
    function reveal(item) {
        const y = item.mapToItem(contentItem, 0, 0).y;
        contentY = Math.max(0, Math.min(Math.max(0, contentHeight - height), y < contentY ? y - 40 : y + item.height > contentY + height ? y + item.height - height + 20 : contentY));
    }
    Column {
        id: all
        width: page.width - 10
        Head { visible: some.visible; topPadding: 0; text: qsTr("Free apps that many people use") }
        Shelf { id: some; visible: apps.length > 0; apps: page.home.picks ?? [] }
        Head { text: qsTr("Categories") }
        Grid {
            id: tiles
            width: parent.width
            columns: Math.max(2, Math.floor(width / Theme.px(190)))
            Repeater {
                model: page.app.store.groups
                Item {
                    id: tile
                    required property var modelData
                    width: Math.floor(tiles.width / tiles.columns)
                    height: Theme.px(58)
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.name
                    Accessible.onPressAction: page.app.showGroup(modelData.id, modelData.name)
                    Keys.onReturnPressed: page.app.showGroup(modelData.id, modelData.name)
                    Keys.onSpacePressed: page.app.showGroup(modelData.id, modelData.name)
                    onActiveFocusChanged: if (activeFocus) page.reveal(this)
                    Rectangle {
                        anchors { fill: parent; margins: 4 }
                        radius: 14
                        color: over.containsMouse ? Theme.hover : Theme.card
                        border.width: tile.activeFocus ? 2 : 1
                        border.color: tile.activeFocus ? Theme.accent : Theme.edge
                        Rectangle { id: sign; x: 9; anchors.verticalCenter: parent.verticalCenter; width: Theme.px(32); height: width; radius: 10; color: Qt.alpha(Theme.accent, 0.16); Glyph { anchors.centerIn: parent; size: Theme.px(18); name: tile.modelData.glyph; color: Theme.accent } }
                        Column {
                            anchors { left: sign.right; leftMargin: 10; right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                            Text { textFormat: Text.PlainText; width: parent.width; elide: Text.ElideRight; text: tile.modelData.name; color: Theme.text; font { pixelSize: Theme.px(13); weight: Font.Medium } }
                            Text { textFormat: Text.PlainText; width: parent.width; elide: Text.ElideRight; text: qsTr("%n app(s)", "", tile.modelData.count); color: Theme.dim; font.pixelSize: Theme.px(11) }
                        }
                        MouseArea { id: over; anchors.fill: parent; hoverEnabled: true; onClicked: page.app.showGroup(tile.modelData.id, tile.modelData.name) }
                    }
                }
            }
        }
        Head { visible: fresh.visible; text: qsTr("New versions") }
        Shelf { id: fresh; visible: apps.length > 0; dates: true; apps: page.home.fresh ?? [] }
        Text { width: parent.width; topPadding: 14; leftPadding: 6; wrapMode: Text.Wrap; text: qsTr("From %1. There are no ratings here: nobody is asked what you look at.").arg(page.app.store.sources.join(", ")); textFormat: Text.PlainText; color: Theme.faint; font.pixelSize: Theme.px(11) }
    }
    Thumb { list: page }
}
