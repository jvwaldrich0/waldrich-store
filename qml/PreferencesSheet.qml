// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

Sheet {
    id: sheet
    required property var app
    readonly property var options: app.store.state.options ?? ({})
    readonly property bool there: options.notices !== undefined
    glyph: "settings"
    light: true
    title: qsTr("Preferences")
    subtitle: "Store " + Qt.application.version
    onAccepted: open = false
    onDismissed: app.rest()
    component Words: Text { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(12) }
    component Line: Item {
        id: line
        property string name
        property string option
        width: parent.width
        height: Theme.px(24)
        Text { textFormat: Text.PlainText; anchors { left: parent.left; right: toggle.left; rightMargin: 8; verticalCenter: parent.verticalCenter } elide: Text.ElideRight; text: line.name; color: Theme.text; font.pixelSize: Theme.px(13) }
        Toggle { id: toggle; enabled: sheet.there; anchors { right: parent.right; verticalCenter: parent.verticalCenter } label: line.name; on: sheet.options[line.option] === true; onToggled: on => sheet.app.store.tell("Set", [line.option, on ? 1 : 0]) }
    }
    Rectangle {
        width: parent.width
        height: inside.height + 24
        radius: 14
        color: Theme.row
        border.color: Theme.edge
        Column {
            id: inside
            x: 14
            y: 12
            width: parent.width - 28
            spacing: 10
            Line { name: qsTr("Look for updates once a day"); option: "automatic" }
            Words { text: qsTr("At no fixed time, and not on battery or on a connection that is paid by use. The database of the system isn't touched by looking.") }
            Line { name: qsTr("Tell me about updates"); option: "notices" }
            Flow {
                width: parent.width
                spacing: 6
                enabled: sheet.options.notices === true
                opacity: enabled ? 1 : 0.45
                Repeater {
                    model: [{ days: 1, name: qsTr("Every day at most") }, { days: 7, name: qsTr("Every week at most") }, { days: 30, name: qsTr("Every month at most") }]
                    Chip { required property var modelData; enter: false; text: modelData.name; set: sheet.options.days === modelData.days; tint: Theme.accent; onClicked: sheet.app.store.tell("Set", ["days", modelData.days]) }
                }
            }
            Words { text: qsTr("One notice for all of them, and never twice for the same ones.") }
        }
    }
    Words { text: qsTr("Nothing is ever installed, updated or removed by itself.") }
    Note { visible: !sheet.there; width: parent.width; glyph: "error"; tint: Theme.warning; title: sheet.app.store.problem("service").title; text: sheet.app.store.problem("service").text }
    Note {
        visible: sheet.app.store.state.engine === false
        width: parent.width
        glyph: "lock"
        title: sheet.app.store.problem("engine").title
        text: sheet.app.store.problem("engine").text + "\n./install.sh --engine"
        actions: [{ name: qsTr("Copy the command"), act: () => { sheet.app.store.copy("./install.sh --engine"); sheet.app.toast(qsTr("The command was copied"), "content-copy"); } }]
    }
    Words { text: qsTr("Sources: %1").arg(sheet.app.store.sources.join(", ")) }
    buttons: [
        PillButton { primary: true; text: qsTr("Done"); onClicked: sheet.dismiss() },
        PillButton { glyph: "refresh"; enabled: sheet.app.store.state.checking === false; text: qsTr("Read the list of apps again"); onClicked: { sheet.app.store.tell("Check", [true]); sheet.app.toast(qsTr("Flatpak and firmware sources are asked for newer descriptions"), "refresh"); } }
    ]
}
