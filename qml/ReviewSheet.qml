// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// The whole list of what would change. Nothing starts before it was shown, and only this list starts.
Sheet {
    id: sheet
    required property var app
    readonly property var store: app.store
    readonly property var it: store.review
    readonly property bool upgrading: it.open && it.steps.some(s => s.kind === "arch" && s.groups.length > 0) && title !== "" && sheet.system
    readonly property bool system: it.steps.some(s => s.kind === "arch" && !s.removing && s.groups.some(g => g.glyph === "refresh"))
    readonly property var manual: upgrading ? app.freshNews.filter(n => n.manual) : []
    property bool seen: false // the news
    readonly property bool can: it.ready && (manual.length === 0 || seen) && store.state.job?.active !== true
    Binding on open { value: sheet.it.open } // not a plain one, which dismiss() would break
    cardWidth: Theme.px(560)
    glyph: it.steps.some(s => s.removing) ? "delete" : "fact-check"
    tint: it.grave ? Theme.warning : Theme.accent
    title: it.title
    subtitle: it.busy ? qsTr("Working out what would change…") : it.ready ? (it.download > 0 ? qsTr("%1 to download").arg(store.size(it.download)) : qsTr("Nothing to download")) : qsTr("It can't be done like this")
    onOpenChanged: if (open) { seen = false; if (it.steps.some(s => s.kind === "arch")) store.readNews(); }
    onDismissed: { it.close(); app.rest(); }
    onAccepted: if (can) store.start()

    component Words: Text { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.1; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(12) }

    Note {
        visible: sheet.store.state.engine === false && sheet.it.steps.some(s => s.kind === "arch")
        width: parent.width
        glyph: "lock"
        title: sheet.store.problem("engine").title
        text: sheet.store.problem("engine").text + " " + qsTr("It is installed once, from the folder with the source of Waldrich Store, and asks for your password:") + "\n./install.sh --engine"
        actions: [{ name: qsTr("Copy the command"), act: () => { sheet.store.copy("./install.sh --engine"); sheet.app.toast(qsTr("The command was copied"), "content-copy"); } }]
    }
    Repeater {
        model: sheet.it.steps
        Column {
            id: step
            required property var modelData
            required property int index
            width: parent.width
            spacing: 10
            Text { visible: sheet.it.steps.length > 1; width: parent.width; topPadding: step.index > 0 ? 8 : 0; text: step.modelData.title; textFormat: Text.PlainText; color: Theme.text; font { pixelSize: Theme.px(14); weight: Font.DemiBold } }
            Rectangle { // while nobody knows yet
                visible: step.modelData.busy
                width: parent.width
                height: Theme.px(40)
                radius: 12
                color: Theme.row
                Glyph { id: wheel; x: 12; anchors.verticalCenter: parent.verticalCenter; size: Theme.px(16); name: "refresh"; color: Theme.dim; RotationAnimation on rotation { running: step.modelData.busy && sheet.visible && Theme.pace > 0; loops: Animation.Infinite; from: 0; to: 360; duration: 1100 } }
                Text { textFormat: Text.PlainText; x: 22 + Theme.px(16); width: parent.width - x - 10; height: parent.height; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight; text: step.modelData.kind === "arch" ? qsTr("Asking pacman's library…") : step.modelData.kind === "flatpak" ? qsTr("Asking Flatpak…") : qsTr("Asking fwupd…"); color: Theme.dim; font.pixelSize: Theme.px(12) }
            }
            Repeater {
                model: step.modelData.problems
                Note {
                    required property var modelData
                    width: step.width
                    glyph: modelData.code === "nothing" ? "info" : "error"
                    tint: modelData.code === "nothing" ? Theme.accent : Theme.warning
                    title: modelData.title
                    text: modelData.text
                    actions: modelData.code === "partial" ? [{ name: qsTr("Update everything, and install it with that"), primary: true, act: () => sheet.store.updateSystem(step.modelData.names) }] : modelData.code === "changed" || modelData.code === "network" ? [{ name: qsTr("Try again"), act: () => sheet.it.again() }] : []
                }
            }
            Repeater { // several packages can do the same
                model: step.modelData.choices
                Rectangle {
                    id: choice
                    required property var modelData
                    width: step.width
                    height: options.height + 20
                    radius: 14
                    color: Theme.row
                    border.color: Theme.edge
                    Column {
                        id: options
                        x: 14
                        y: 10
                        width: parent.width - 28
                        spacing: 2
                        Words { text: qsTr("It needs “%1”, and several packages are that. Which one?").arg(choice.modelData.need); bottomPadding: 4 }
                        Repeater {
                            model: choice.modelData.options
                            Item {
                                id: option
                                required property var modelData
                                readonly property bool on: modelData.name === choice.modelData.chosen
                                width: options.width
                                height: Theme.px(32)
                                activeFocusOnTab: true
                                Accessible.role: Accessible.RadioButton
                                Accessible.name: modelData.name
                                Accessible.checked: on
                                Accessible.onPressAction: pick()
                                Keys.onSpacePressed: pick()
                                function pick() { sheet.it.choose(step.index, choice.modelData.chosen, modelData.name); }
                                Rectangle { id: dot; anchors.verticalCenter: parent.verticalCenter; width: Theme.px(16); height: width; radius: width / 2; color: "transparent"; border.width: option.on ? Theme.px(5) : 1.5; border.color: option.on || option.activeFocus ? Theme.accent : Theme.faint }
                                Text { x: dot.width + 10; width: parent.width - x; height: parent.height; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight; text: option.modelData.name + (option.modelData.text ? " — " + option.modelData.text : ""); textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(12) }
                                MouseArea { anchors.fill: parent; onClicked: option.pick() }
                            }
                        }
                    }
                }
            }
            Repeater {
                model: step.modelData.groups
                Rectangle {
                    id: group
                    required property var modelData
                    required property int index
                    readonly property int many: modelData.items.length
                    property bool open: many <= 8 || modelData.strong
                    width: step.width
                    height: lines.height + 20
                    radius: 14
                    color: modelData.strong ? Qt.alpha(Theme.warning, 0.1) : Theme.row
                    border.color: modelData.strong ? Qt.alpha(Theme.warning, 0.4) : Theme.edge
                    Column {
                        id: lines
                        x: 14
                        y: 10
                        width: parent.width - 28
                        spacing: 4
                        Item {
                            width: parent.width
                            height: Theme.px(20)
                            Glyph { y: 2; size: Theme.px(16); name: group.modelData.glyph; color: group.modelData.strong ? Theme.warning : Theme.accent }
                            Text { textFormat: Text.PlainText; x: 8 + Theme.px(16); width: parent.width - x; height: parent.height; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight; text: group.modelData.name + " · " + group.many; color: Theme.text; font { pixelSize: Theme.px(13); weight: Font.DemiBold } }
                        }
                        Repeater {
                            model: group.open ? group.modelData.items : group.modelData.items.slice(0, 5)
                            Column {
                                id: line
                                required property var modelData
                                width: lines.width
                                spacing: 1
                                Item {
                                    width: parent.width
                                    height: Theme.px(20)
                                    Text { id: named; x: 8 + Theme.px(16); width: Math.min(implicitWidth, parent.width * 0.5); height: parent.height; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight; text: line.modelData.name; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(12) }
                                    Text { anchors { left: named.right; leftMargin: 8; right: parent.right; rightMargin: turn.visible ? turn.width + 6 : 0 } height: parent.height; verticalAlignment: Text.AlignVCenter; horizontalAlignment: Text.AlignRight; elide: Text.ElideMiddle; text: line.modelData.note ?? ""; textFormat: Text.PlainText; color: Theme.dim; font { pixelSize: Theme.px(11); features: ({ "tnum": 1 }) } }
                                    Glyph { id: turn; visible: line.modelData.restart === true; anchors { right: parent.right; verticalCenter: parent.verticalCenter } size: 14; name: "restart-alt"; color: Theme.warning }
                                }
                                Repeater { // what a Flatpak may reach, or may reach now
                                    model: [...(line.modelData.permissions ?? []), ...(line.modelData.fresh ?? []).map(f => ({ text: qsTr("New: %1").arg(f.text), glyph: "warning", weight: 2 }))]
                                    Row { id: may; required property var modelData; x: 8 + Theme.px(16); width: lines.width - x; spacing: 7; Glyph { size: Theme.px(13); name: may.modelData.glyph; color: may.modelData.weight === 2 ? Theme.warning : Theme.dim } Text { width: parent.width - 7 - Theme.px(13); wrapMode: Text.Wrap; text: may.modelData.text; textFormat: Text.PlainText; color: may.modelData.weight === 2 ? Theme.warning : Theme.dim; font.pixelSize: Theme.px(11) } }
                                }
                                Words { visible: text !== ""; x: 8 + Theme.px(16); width: parent.width - x; font.pixelSize: Theme.px(11); text: [line.modelData.encryption ? qsTr("If the disk is encrypted with the key in this computer's chip (TPM), have the recovery key at hand: it may be asked for after this.") : "", line.modelData.power ? qsTr("It has to be plugged into the power supply.") : "", line.modelData.minutes > 0 ? qsTr("Takes about %n minute(s). Don't turn the computer off.", "", line.modelData.minutes) : ""].filter(t => t).join(" ") }
                            }
                        }
                        PillButton { visible: !group.open; x: 8 + Theme.px(16); implicitHeight: Theme.px(26); text: qsTr("Show all %1").arg(group.many); onClicked: group.open = true }
                    }
                }
            }
            Rectangle { // optional ones
                visible: step.modelData.optionals.length > 0
                width: parent.width
                height: extras.height + 20
                radius: 14
                color: Theme.row
                border.color: Theme.edge
                Column {
                    id: extras
                    x: 14
                    y: 10
                    width: parent.width - 28
                    spacing: 2
                    Text { textFormat: Text.PlainText; width: parent.width; bottomPadding: 4; wrapMode: Text.Wrap; text: qsTr("Works without these, and does more with them"); color: Theme.text; font { pixelSize: Theme.px(13); weight: Font.DemiBold } }
                    Repeater {
                        model: step.modelData.optionals.slice(0, 25)
                        Item {
                            id: extra
                            required property var modelData
                            readonly property bool on: step.modelData.groups.some(g => g.items.some(i => i.name === modelData.name))
                            width: extras.width
                            height: Math.max(Theme.px(28), named_.implicitHeight + 8)
                            Tick { id: tick; y: Theme.px(4); on: extra.on; enabled: !step.modelData.busy; label: extra.modelData.name; onToggled: on => sheet.it.extra(step.index, extra.modelData.name, on) }
                            Text { id: named_; x: tick.width + 10; width: parent.width - x; anchors.verticalCenter: parent.verticalCenter; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight; text: extra.modelData.name + (extra.modelData.text ? " — " + extra.modelData.text : ""); textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(12) }
                        }
                    }
                }
            }
            Words {
                visible: step.modelData.groups.length > 0 && step.modelData.kind !== "firmware"
                readonly property real disk: step.modelData.disk
                text: [step.modelData.download > 0 ? qsTr("%1 to download.").arg(sheet.store.size(step.modelData.download)) : "", disk > 0 ? qsTr("Uses %1 more on the disk.").arg(sheet.store.size(disk)) : disk < 0 ? qsTr("Frees %1 on the disk.").arg(sheet.store.size(-disk)) : "", step.modelData.room > 0 ? qsTr("%1 are free.").arg(sheet.store.size(step.modelData.room)) : "", step.modelData.boot >= 0 && step.modelData.boot < 150e6 ? qsTr("There are only %1 free where the kernels are (/boot).").arg(sheet.store.size(step.modelData.boot)) : ""].filter(t => t).join(" ")
            }
        }
    }
    Note { visible: sheet.it.restart && sheet.it.ready; width: parent.width; glyph: "restart-alt"; tint: Theme.warning; title: qsTr("The computer has to restart afterwards"); text: qsTr("It changes the kernel, the graphics driver or something else that is in use all the time. Restart when it suits you.") }
    Note { visible: sheet.upgrading && sheet.store.news.problem === true; width: parent.width; glyph: "newspaper"; tint: Theme.dim; title: qsTr("The news of Arch Linux can't be read now"); text: qsTr("Sometimes they say that something has to be done by hand before an update: archlinux.org/news") }
    Column {
        visible: sheet.manual.length > 0
        width: parent.width
        spacing: 8
        Text { textFormat: Text.PlainText; width: parent.width; wrapMode: Text.Wrap; text: qsTr("Read this before the update"); color: Theme.text; font { pixelSize: Theme.px(14); weight: Font.DemiBold } }
        Repeater { model: sheet.manual; NewsItem { required property var modelData; width: parent.width; app: sheet.app; it: modelData } }
        Item {
            width: parent.width
            height: Math.max(Theme.px(28), done.implicitHeight)
            Tick { id: read; y: Theme.px(4); on: sheet.seen; label: qsTr("I read it"); onToggled: on => sheet.seen = on }
            Text { id: done; textFormat: Text.PlainText; x: read.width + 10; width: parent.width - x; anchors.verticalCenter: parent.verticalCenter; wrapMode: Text.Wrap; text: qsTr("I read it, and did what has to be done first"); color: Theme.text; font.pixelSize: Theme.px(13); MouseArea { anchors.fill: parent; onClicked: sheet.seen = !sheet.seen } }
        }
    }
    Note { visible: sheet.store.state.job?.active === true; width: parent.width; glyph: "info"; title: qsTr("Something else is being done"); text: qsTr("One change after the other. This can start when that is over.") }
    buttons: [
        PillButton { enabled: sheet.can && !(sheet.store.state.engine === false && sheet.it.steps.some(s => s.kind === "arch")); primary: true; danger: sheet.it.steps.some(s => s.removing); glyph: "check"; text: sheet.it.steps.some(s => s.removing) ? qsTr("Remove") : sheet.system || sheet.it.steps.every(s => s.groups.every(g => g.glyph === "refresh")) ? qsTr("Update") : qsTr("Install"); onClicked: sheet.store.start() },
        PillButton { text: qsTr("Cancel"); onClicked: sheet.dismiss() }
    ]
}
