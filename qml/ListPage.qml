// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// What a search found, a category, or what is installed.
Item {
    id: page
    required property var app
    property alias list: grid
    readonly property bool mine: app.view === "installed"
    readonly property bool searching: app.view === "search"
    Flow {
        id: tools
        width: parent.width
        spacing: 6
        visible: page.mine
        height: visible ? implicitHeight + 8 : 0
        Chip { text: qsTr("Apps"); set: !page.app.packages; tint: Theme.accent; onClicked: page.app.listInstalled(false, page.app.sort) }
        Chip { text: qsTr("All packages"); set: page.app.packages; tint: Theme.accent; onClicked: page.app.listInstalled(true, page.app.sort) }
        Item { width: 8; height: 28 }
        Repeater {
            model: [{ id: "name", name: qsTr("By name") }, { id: "size", name: qsTr("By size") }, { id: "date", name: qsTr("Newest first") }]
            Chip { required property var modelData; text: modelData.name; set: page.app.sort === modelData.id; tint: Theme.accent; onClicked: page.app.listInstalled(page.app.packages, modelData.id) }
        }
    }
    GridView {
        id: grid
        anchors { fill: parent; topMargin: tools.height }
        clip: true
        model: page.app.store.rows
        cellWidth: Math.floor((width - 8) / Math.max(1, Math.floor((width - 8) / Theme.px(290))))
        cellHeight: Theme.px(88)
        boundsBehavior: Flickable.StopAtBounds
        keyNavigationEnabled: true
        activeFocusOnTab: true
        currentIndex: 0
        reuseItems: true
        Accessible.role: Accessible.List
        Accessible.name: page.app.heading
        Keys.onReturnPressed: if (count > 0) page.app.open(page.app.store.rows.at(currentIndex).key)
        Keys.onEnterPressed: if (count > 0) page.app.open(page.app.store.rows.at(currentIndex).key)
        delegate: AppCard {
            required property int index
            required property var model
            width: grid.cellWidth
            height: grid.cellHeight
            app: model.app
            current: GridView.isCurrentItem && grid.activeFocus
            note: page.mine && app.size > 0 ? page.app.store.size(app.size) + (page.app.sort === "date" && app.at > 0 ? " · " + page.app.store.date(app.at) : "") + (app.summary ? " · " + app.summary : "") : ""
            onClicked: { grid.currentIndex = index; page.app.open(app.key); }
        }
        footer: Item {
            width: grid.width
            height: page.searching ? foot.height + 24 : 8
            Column {
                id: foot
                visible: page.searching
                y: 14
                width: parent.width
                spacing: 8
                Text { textFormat: Text.PlainText; visible: grid.count > 0 && page.app.store.more(); width: parent.width; horizontalAlignment: Text.AlignHCenter; text: qsTr("There is more. Another word makes the list shorter."); color: Theme.dim; font.pixelSize: Theme.px(12) }
                PillButton { anchors.horizontalCenter: parent.horizontalCenter; glyph: "forum"; text: qsTr("Search the AUR too"); onClicked: page.app.showAur(page.app.words) }
                Text { textFormat: Text.PlainText; width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap; text: qsTr("There anybody can publish, and nobody checks it. The words that you search for are sent to aur.archlinux.org."); color: Theme.faint; font.pixelSize: Theme.px(11) }
            }
        }
    }
    Thumb { list: grid }
    Empty { shown: grid.count === 0 && page.app.store.ready; y: 110; glyph: "search"; text: page.searching ? qsTr("No app and no package fits “%1”.").arg(page.app.words) : qsTr("Nothing is here.") }
}
