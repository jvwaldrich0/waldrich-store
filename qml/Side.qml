// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Where to go, and what is being done right now.
Item {
    id: side
    required property var app
    readonly property var store: app.store

    component Row_: Rectangle {
        id: row
        property string glyph
        property string name
        property int badge: 0
        property bool on: false
        signal clicked
        width: all.width
        height: Theme.px(34)
        radius: 10
        color: on ? Qt.alpha(Theme.accent, Theme.dark ? 0.26 : 0.18) : area.containsMouse ? Theme.hover : "transparent"
        border.width: activeFocus ? 2 : 0
        border.color: Theme.accent
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: badge > 0 ? name + ", " + badge : name
        Accessible.selected: on
        Accessible.onPressAction: clicked()
        Keys.onSpacePressed: clicked()
        Keys.onReturnPressed: clicked()
        Glyph { x: 9; anchors.verticalCenter: parent.verticalCenter; size: Theme.px(16); name: row.glyph; color: row.on ? Theme.accent : Theme.dim }
        Text { textFormat: Text.PlainText; x: 18 + Theme.px(16); width: parent.width - x - 10 - (dot.visible ? dot.width + 4 : 0); height: parent.height; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight; text: row.name; color: Theme.text; font.pixelSize: Theme.px(13) }
        Rectangle {
            id: dot
            visible: row.badge > 0
            anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
            width: Math.max(Theme.px(20), count.implicitWidth + 12)
            height: Theme.px(18)
            radius: height / 2
            color: Theme.accent
            Text { textFormat: Text.PlainText; id: count; anchors.centerIn: parent; text: row.badge; color: Theme.accentText; font { pixelSize: Theme.px(11); weight: Font.DemiBold; features: ({ "tnum": 1 }) } }
        }
        MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; onClicked: row.clicked() }
    }
    component Head: Text { textFormat: Text.PlainText; width: all.width; height: Theme.px(32); leftPadding: 10; bottomPadding: 6; verticalAlignment: Text.AlignBottom; elide: Text.ElideRight; color: Theme.dim; font { pixelSize: Theme.px(11); weight: Font.DemiBold } }

    Flickable {
        id: list
        anchors { fill: parent; bottomMargin: job.visible ? job.height + 8 : 0 }
        contentHeight: all.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height
        Column {
            id: all
            width: side.width
            spacing: 2
            Row_ { glyph: "storefront"; name: qsTr("Discover apps"); on: side.app.view === "browse"; onClicked: side.app.browse() }
            Row_ { glyph: "apps"; name: qsTr("Installed"); on: side.app.view === "installed"; onClicked: side.app.showInstalled() }
            Row_ { glyph: "update"; name: qsTr("Updates"); badge: side.store.updates.count ?? 0; on: side.app.view === "updates"; onClicked: side.app.showUpdates() }
            Head { text: qsTr("Categories") }
            Repeater {
                model: side.store.groups
                Row_ { required property var modelData; glyph: modelData.glyph; name: modelData.name; on: side.app.view === "group" && side.app.group === modelData.id; onClicked: side.app.showGroup(modelData.id, modelData.name) }
            }
        }
    }
    Rectangle { // the job
        id: job
        readonly property var state_: side.store.state
        readonly property var now: state_.job ?? ({})
        readonly property bool ended: now.active === false && now.result !== undefined
        visible: now.active === true || ended
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: Theme.px(62)
        radius: 12
        color: over.containsMouse ? Theme.hover : Theme.card
        border.width: activeFocus ? 2 : 1
        border.color: activeFocus ? Theme.accent : Theme.edge
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: title.text + ". " + what.text
        Accessible.onPressAction: side.app.showJob()
        Keys.onSpacePressed: side.app.showJob()
        Keys.onReturnPressed: side.app.showJob()
        Glyph { id: sign; x: 11; y: Theme.px(11); size: Theme.px(16); name: !job.ended ? "download" : job.now.result === "done" ? "check-circle" : "error"; color: !job.ended ? Theme.accent : job.now.result === "done" ? Theme.good : Theme.warning }
        Text { id: title; anchors { left: sign.right; leftMargin: 9; right: parent.right; rightMargin: 10 } y: Theme.px(9); elide: Text.ElideRight; text: job.state_.title ?? ""; textFormat: Text.PlainText; color: Theme.text; font { pixelSize: Theme.px(12); weight: Font.DemiBold } }
        Text { id: what; anchors { left: title.left; right: title.right } y: Theme.px(26); elide: Text.ElideRight; text: job.ended ? side.store.result(job.now.result) : side.app.stage(job.now); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(11) }
        Meter { visible: !job.ended; anchors { left: title.left; right: title.right } y: Theme.px(47); height: 4; part: Math.max(0, job.state_.percent ?? 0) / 100 }
        MouseArea { id: over; anchors.fill: parent; hoverEnabled: true; onClicked: side.app.showJob() }
    }
}
