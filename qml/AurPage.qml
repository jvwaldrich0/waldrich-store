// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// What anybody published. It can be looked at here, and is built by paru, in a terminal.
Item {
    id: page
    required property var app
    readonly property var store: app.store
    readonly property var it: store.aur
    readonly property var one: it.open ?? null
    property bool changes: false
    onOneChanged: if (!one) changes = false

    Flickable {
        id: list
        visible: !page.one
        anchors.fill: parent
        contentHeight: all.height + 20
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        Column {
            id: all
            width: list.width - 12
            spacing: 10
            Note { width: parent.width; glyph: "warning"; tint: Theme.warning; title: qsTr("These aren't packages of Arch Linux"); text: qsTr("Anybody can put something into the AUR, also something harmful, and it was done before. What you install from there runs a script of a stranger on your computer. Read it first, and what changed in it since the last time.") }
            Note { visible: (page.it.problem ?? "") !== ""; width: parent.width; glyph: "error"; tint: Theme.danger; title: page.it.problem ?? "" }
            Text { textFormat: Text.PlainText; visible: page.it.busy === true; width: parent.width; text: qsTr("Asking aur.archlinux.org…"); color: Theme.dim; font.pixelSize: Theme.px(13) }
            Text { visible: page.it.busy === false && !page.it.problem && (page.it.items ?? []).length === 0; width: parent.width; wrapMode: Text.Wrap; text: page.it.mine ? qsTr("What you have from the AUR is as new as there.") : qsTr("The AUR has nothing for “%1”.").arg(page.it.query ?? ""); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(13) }
            Repeater {
                model: page.it.items ?? []
                Rectangle {
                    id: row
                    required property var modelData
                    width: all.width
                    height: Theme.px(54)
                    radius: 12
                    color: over.containsMouse ? Theme.hover : Theme.card
                    border.width: activeFocus ? 2 : 1
                    border.color: activeFocus ? Theme.accent : Theme.edge
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Button
                    Accessible.name: modelData.name
                    Accessible.description: modelData.summary
                    Accessible.onPressAction: page.store.openAur(modelData.name)
                    Keys.onReturnPressed: page.store.openAur(modelData.name)
                    Keys.onSpacePressed: page.store.openAur(modelData.name)
                    Column {
                        anchors { left: parent.left; leftMargin: 14; right: more.left; rightMargin: 10; verticalCenter: parent.verticalCenter }
                        spacing: 2
                        Text { width: parent.width; elide: Text.ElideRight; text: row.modelData.name; textFormat: Text.PlainText; color: Theme.text; font { pixelSize: Theme.px(13); weight: Font.DemiBold } }
                        Text { width: parent.width; elide: Text.ElideRight; text: row.modelData.summary; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(12) }
                    }
                    Text { textFormat: Text.PlainText; id: more; anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter } text: row.modelData.votes !== undefined ? (row.modelData.installed ? qsTr("Installed") + " · " : "") + qsTr("%n vote(s)", "", row.modelData.votes) : ""; color: Theme.dim; font.pixelSize: Theme.px(11) }
                    MouseArea { id: over; anchors.fill: parent; hoverEnabled: true; onClicked: page.store.openAur(row.modelData.name) }
                }
            }
        }
        Thumb { list: list }
    }
    Column { // one of them
        id: top
        visible: !!page.one
        width: parent.width - 4
        spacing: 10
        Text { width: parent.width; elide: Text.ElideRight; text: (page.one?.name ?? "") + "  " + (page.one?.version ?? ""); textFormat: Text.PlainText; color: Theme.text; font { pixelSize: Theme.px(18); weight: Font.Bold } }
        Text { width: parent.width; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight; text: page.one?.summary ?? ""; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(13) }
        Text { visible: !!page.one?.changed; width: parent.width; wrapMode: Text.Wrap; text: [page.one?.maintainer ? qsTr("Looked after by %1").arg(page.one.maintainer) : qsTr("Nobody looks after it"), qsTr("%n vote(s)", "", page.one?.votes ?? 0), qsTr("there since %1").arg(page.store.date(page.one?.first ?? 0)), qsTr("changed on %1").arg(page.store.date(page.one?.changed ?? 0)), page.one?.outdated ? qsTr("marked as out of date") : ""].filter(t => t).join(" · "); textFormat: Text.PlainText; color: page.one?.maintainer ? Theme.dim : Theme.warning; font.pixelSize: Theme.px(12) }
        Note { visible: (page.one?.problem ?? "") !== ""; width: parent.width; glyph: "error"; tint: Theme.danger; title: page.one?.problem ?? "" }
        Flow {
            width: parent.width
            spacing: 6
            Chip { text: qsTr("What it does (PKGBUILD)"); set: !page.changes; tint: Theme.accent; onClicked: page.changes = false }
            Chip { text: qsTr("What changed last"); set: page.changes; tint: Theme.accent; onClicked: page.changes = true }
        }
    }
    Rectangle {
        visible: !!page.one
        anchors { left: parent.left; right: parent.right; rightMargin: 4; top: top.bottom; topMargin: 10; bottom: foot.top; bottomMargin: 10 }
        radius: 12
        color: Theme.field
        border.color: Theme.edge
        Flickable {
            id: code
            anchors { fill: parent; margins: 10 }
            contentWidth: Math.max(width, body.implicitWidth)
            contentHeight: body.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            TextEdit {
                id: body
                readOnly: true
                selectByMouse: true
                activeFocusOnTab: true
                textFormat: TextEdit.PlainText
                color: Theme.text
                selectionColor: Qt.alpha(Theme.accent, 0.5)
                font { family: "monospace"; pixelSize: Theme.px(12) }
                Accessible.name: page.changes ? qsTr("What changed last") : "PKGBUILD"
                readonly property string field: page.changes ? "diff" : "recipe"
                text: page.one?.[field] || (page.one?.[field + "Failed"] ? qsTr("The AUR didn't give it. Read it in the browser before you build it.") : qsTr("Asking aur.archlinux.org…"))
            }
        }
        Thumb { list: code }
        Thumb { list: code; flat: true }
    }
    Column {
        id: foot
        visible: !!page.one
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        spacing: 8
        Text { width: parent.width; wrapMode: Text.Wrap; text: qsTr("Waldrich Store doesn't build it. This opens a terminal with “%1”, which shows the script again and asks before each step.").arg(page.store.paru(page.one?.name ?? "")); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(12) }
        Flow {
            width: parent.width
            spacing: 8
            PillButton { visible: page.store.canBuild(); enabled: !!page.one?.recipe; glyph: "terminal"; text: qsTr("Build it in a terminal"); onClicked: page.app.build(page.one.name) }
            PillButton { glyph: "content-copy"; text: qsTr("Copy the command"); onClicked: { page.store.copy(page.store.paru(page.one.name)); page.app.toast(qsTr("The command was copied"), "content-copy"); } }
            PillButton { visible: !!page.one?.address; glyph: "open-in-new"; text: qsTr("In the browser"); onClicked: page.app.visit(page.one.address) }
        }
    }
}
