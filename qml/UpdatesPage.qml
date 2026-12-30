// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Everything that is newer somewhere, and what the system says about itself.
Flickable {
    id: page
    required property var app
    readonly property var store: app.store
    readonly property var it: store.updates
    readonly property var system: it.system ?? []
    readonly property var flatpaks: it.flatpaks ?? []
    readonly property var firmware: it.firmware ?? []
    readonly property var news: app.freshNews
    readonly property bool busy: store.state.job?.active === true
    property bool unfolded: false
    contentHeight: all.height + 24
    clip: true
    boundsBehavior: Flickable.StopAtBounds

    component Line: Item {
        id: line
        property var it_: ({})
        property string note
        property bool alone: false
        signal wanted
        width: parent.width
        height: Theme.px(44)
        AppIcon { id: icon; x: 14; anchors.verticalCenter: parent.verticalCenter; size: 28; app: ({ name: line.it_.title || line.it_.name, icon: line.it_.icon, theme: line.it_.theme, kind: line.it_.isApp || line.it_.app ? "app" : "package" }) }
        Column {
            anchors { left: icon.right; leftMargin: 12; right: side.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
            Text { width: parent.width; elide: Text.ElideRight; text: line.it_.title || line.it_.name || ""; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(13) }
            Text { width: parent.width; elide: Text.ElideRight; text: line.note; textFormat: Text.PlainText; color: Theme.dim; font { pixelSize: Theme.px(11); features: ({ "tnum": 1 }) } }
        }
        Row {
            id: side
            anchors { right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
            spacing: 8
            Glyph { visible: line.it_.restart === true; anchors.verticalCenter: parent.verticalCenter; size: Theme.px(16); name: "restart-alt"; color: Theme.warning; Accessible.role: Accessible.StaticText; Accessible.name: qsTr("Needs a restart") }
            Text { textFormat: Text.PlainText; visible: line.it_.download > 0; anchors.verticalCenter: parent.verticalCenter; text: page.store.size(line.it_.download ?? 0); color: Theme.dim; font.pixelSize: Theme.px(11) }
            PillButton { visible: line.alone; enabled: !page.busy; implicitHeight: Theme.px(28); text: qsTr("Update"); onClicked: line.wanted() }
        }
    }
    component Box: Rectangle {
        id: box
        property string title
        property string text
        property string action
        property string glyph
        default property alias lines: inner.data
        signal wanted
        width: all.width
        height: inner.y + inner.height + 10
        radius: 16
        color: Theme.card
        border.color: Theme.edge
        Glyph { id: sign; x: 16; y: 17; size: Theme.px(20); name: box.glyph; color: Theme.accent }
        Column {
            id: head
            anchors { left: sign.right; leftMargin: 14; right: button.left; rightMargin: 10 }
            y: 12
            spacing: 2
            Text { textFormat: Text.PlainText; width: parent.width; elide: Text.ElideRight; text: box.title; color: Theme.text; font { pixelSize: Theme.px(14); weight: Font.DemiBold } }
            Text { width: parent.width; wrapMode: Text.Wrap; text: box.text; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(12) }
        }
        PillButton { id: button; visible: box.action !== ""; width: visible ? implicitWidth : 0; enabled: !page.busy; anchors { right: parent.right; rightMargin: 12 } y: 12; primary: true; text: box.action; onClicked: box.wanted() }
        Column { id: inner; y: Math.max(head.y + head.height, Theme.px(32) + 14) + 6; width: parent.width }
    }

    Column {
        id: all
        width: page.width - 12
        spacing: 12
        Item {
            width: parent.width
            height: Math.max(said.height, act.height)
            Column {
                id: said
                anchors { left: parent.left; leftMargin: 4; right: act.left; rightMargin: 12; verticalCenter: parent.verticalCenter }
                spacing: 2
                Text { textFormat: Text.PlainText; width: parent.width; wrapMode: Text.Wrap; text: page.store.state.checking ? qsTr("Looking for updates…") : page.it.count > 0 ? qsTr("%n update(s)", "", page.it.count) : page.it.at > 0 ? qsTr("Everything is up to date") : qsTr("Not looked yet"); color: Theme.text; font { pixelSize: Theme.px(20); weight: Font.Bold } }
                Text { textFormat: Text.PlainText; width: parent.width; wrapMode: Text.Wrap; text: qsTr("Last looked: %1").arg(page.store.ago(page.it.at ?? 0)); color: Theme.dim; font.pixelSize: Theme.px(12) }
            }
            Row {
                id: act
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                spacing: 8
                PillButton { visible: page.width > Theme.px(460) || page.it.count === 0; enabled: page.store.state.checking === false && !page.busy; glyph: "refresh"; text: qsTr("Look now"); onClicked: page.app.check() }
                PillButton { visible: page.system.length + page.flatpaks.length > 0; enabled: !page.busy; primary: true; glyph: "update"; text: qsTr("Update everything"); onClicked: page.store.updateAll() }
            }
        }
        Note { visible: page.store.state.options === undefined; width: parent.width; glyph: "error"; tint: Theme.danger; title: page.store.problem("service").title; text: page.store.problem("service").text }
        Note { visible: page.it.interrupted === true; width: parent.width; glyph: "warning"; tint: Theme.danger; title: qsTr("The last change was interrupted"); text: qsTr("The computer or the program ended while packages were being changed, so some may be new and others old. Update everything before anything else: that puts it right in most cases. In a terminal: sudo pacman -Syu") }
        Note { visible: !!page.it.lock && !page.it.lock.by && !page.busy; width: parent.width; glyph: "lock"; tint: Theme.warning; title: qsTr("The lock of pacman is there, and no program that uses it"); text: qsTr("A change of packages was interrupted at %1. This app never takes the lock away, as another program could be using it after all. When you are sure that none is running: sudo rm %2").arg(page.store.date(page.it.lock?.since ?? 0)).arg(page.it.lock?.path ?? "") }
        Note { visible: (page.it.restart ?? []).length > 0; width: parent.width; glyph: "restart-alt"; tint: Theme.warning; title: qsTr("Restart the computer to finish the update"); text: qsTr("New since it started: %1. Until then, some things may not work, like plugging in a new device.").arg((page.it.restart ?? []).slice(0, 8).join(", ")) }
        Note { visible: (page.it.problem ?? "") !== "" && page.it.problem !== "copy"; width: parent.width; glyph: "error"; tint: Theme.warning; title: page.store.problem(page.it.problem ?? "").title; text: page.store.problem(page.it.problem ?? "", (page.it.details ?? []).slice(0, 2)).text }
        Note { visible: (page.it.flatpakProblems ?? []).length > 0; width: parent.width; glyph: "error"; tint: Theme.warning; title: qsTr("Not every Flatpak source answered"); text: (page.it.flatpakProblems ?? []).slice(0, 2).join("\n") }

        Box { // Arch: all of it or nothing
            visible: page.system.length > 0
            glyph: "account-tree"
            title: qsTr("The system: %n package(s)", "", page.system.length)
            text: qsTr("%1 to download. Arch Linux only works when everything is updated together, so there is no way to pick some of it.").arg(page.store.size(page.it.systemSize ?? 0)) + (page.it.restartAfter ? " " + qsTr("The computer has to restart afterwards.") : "")
            action: page.flatpaks.length > 0 ? qsTr("Update") : ""
            onWanted: page.store.updateSystem()
            Repeater {
                model: page.unfolded ? page.system : page.system.slice(0, 6)
                Line { required property var modelData; it_: modelData; note: (modelData.title !== modelData.name ? modelData.name + " · " : "") + modelData.old + " → " + modelData.version }
            }
            Item { visible: page.system.length > 6; width: parent.width; height: Theme.px(28) + 8; PillButton { x: 14; y: 4; implicitHeight: Theme.px(28); text: page.unfolded ? qsTr("Show less") : qsTr("Show all %1").arg(page.system.length); onClicked: page.unfolded = !page.unfolded } }
        }
        Box {
            visible: page.flatpaks.length > 0
            glyph: "box"
            title: qsTr("Flatpak apps: %1").arg(page.flatpaks.length)
            text: qsTr("Each of them can be updated alone.") + (page.it.flatpakSize > 0 ? " " + qsTr("Up to %1 to download.").arg(page.store.size(page.it.flatpakSize)) : "")
            action: page.system.length > 0 ? qsTr("Update") : ""
            onWanted: page.store.updateFlatpaks()
            Repeater {
                model: page.flatpaks
                Line { required property var modelData; it_: modelData; alone: true; note: modelData.app ? modelData.id : qsTr("What Flatpak apps run on"); onWanted: page.store.updateFlatpak(modelData.installation, modelData.ref) }
            }
        }
        Box {
            visible: page.firmware.length > 0
            glyph: "memory"
            title: qsTr("Firmware: %n device(s)", "", page.firmware.length)
            text: qsTr("The program inside of a device. Never with the rest: one at a time, plugged into the power supply, and not turned off while it runs.")
            Repeater {
                model: page.firmware
                Line { required property var modelData; it_: ({ title: modelData.name, download: modelData.download, restart: modelData.restart || modelData.off, app: false }); alone: true; note: modelData.old + " → " + modelData.version + (modelData.urgent ? " · " + qsTr("important") : ""); onWanted: page.store.updateFirmware(modelData.device, modelData.version, modelData.name) }
            }
        }
        Column { // the news of Arch
            visible: page.news.length > 0
            width: parent.width
            spacing: 8
            Text { textFormat: Text.PlainText; width: parent.width; topPadding: 6; text: qsTr("News of Arch Linux since your last update"); wrapMode: Text.Wrap; color: Theme.text; font { pixelSize: Theme.px(15); weight: Font.DemiBold } }
            Repeater { model: page.news; NewsItem { required property var modelData; width: all.width; app: page.app; it: modelData } }
        }
        Column { // what doesn't come by itself
            visible: [page.it.held, page.it.foreign, page.it.leftovers].some(l => (l ?? []).length > 0)
            width: parent.width
            spacing: 8
            Text { textFormat: Text.PlainText; width: parent.width; topPadding: 6; text: qsTr("Good to know"); color: Theme.text; font { pixelSize: Theme.px(15); weight: Font.DemiBold } }
            Note { visible: (page.it.held ?? []).length > 0; width: parent.width; glyph: "stop"; tint: Theme.dim; title: qsTr("%n package(s) stay old because pacman.conf says so", "", (page.it.held ?? []).length); text: (page.it.held ?? []).slice(0, 12).join(", ") + ((page.it.held ?? []).length > 12 ? "…" : "") + ". " + qsTr("What needs them newer may stop working.") }
            Note { visible: (page.it.foreign ?? []).length > 0; width: parent.width; glyph: "forum"; tint: Theme.dim; title: qsTr("%n package(s) are in no repository", "", (page.it.foreign ?? []).length); text: qsTr("They come from the AUR or from a file, and aren't updated here. To look, their names are sent to aur.archlinux.org."); actions: [{ name: qsTr("Look in the AUR"), act: () => page.app.askAur() }] }
            Note { visible: (page.it.leftovers ?? []).length > 0; width: parent.width; glyph: "description"; tint: Theme.dim; title: qsTr("%n new file(s) of settings wait for you", "", (page.it.leftovers ?? []).length); text: qsTr("You changed the settings of these, so the new ones were put next to them. Compare them, for example with pacdiff:") + "\n" + (page.it.leftovers ?? []).slice(0, 8).join("\n") }
        }
    }
    Thumb { list: page }
}
