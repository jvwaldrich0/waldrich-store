// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// What is being done, and how it ended.
Sheet {
    id: sheet
    required property var app
    readonly property var store: app.store
    readonly property var job: store.state.job ?? ({})
    readonly property bool active: job.active === true
    readonly property string result: active ? "" : job.result ?? ""
    readonly property int percent: store.state.percent ?? -1
    property bool logged: false
    light: true
    cardWidth: Theme.px(540)
    glyph: active ? "download" : result === "done" ? "check-circle" : result === "stopped" ? "stop" : "error"
    tint: active ? Theme.accent : result === "done" ? Theme.good : result === "failed" || result === "broken" ? Theme.danger : Theme.warning
    title: active ? store.state.title ?? "" : result ? store.result(result) : qsTr("Nothing is being done")
    subtitle: active ? app.stage(job) : store.state.title ?? ""
    onOpenChanged: if (open) { logged = false; }
    onLoggedChanged: if (logged) store.readLog()
    onDismissed: { if (!active && result) store.tell("Forget"); app.rest(); }
    onAccepted: dismiss()
    onActiveChanged: if (!active && open && logged) store.readLog()
    component Words: Text { width: parent.width; wrapMode: Text.Wrap; lineHeight: 1.12; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(12) }

    Column {
        visible: sheet.active
        width: parent.width
        spacing: 8
        Meter { width: parent.width; height: 8; part: Math.max(0, sheet.percent) / 100 }
        Item {
            width: parent.width
            height: Theme.px(16)
            Text { width: parent.width - Theme.px(60); elide: Text.ElideMiddle; text: sheet.job.what ?? ""; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(11) }
            Text { textFormat: Text.PlainText; anchors.right: parent.right; text: sheet.percent >= 0 ? sheet.percent + " %" : ""; color: Theme.dim; font { pixelSize: Theme.px(11); features: ({ "tnum": 1 }) } }
        }
        Words { text: sheet.job.asking ? qsTr("The desktop asks for your password.") : sheet.job.stoppable ? qsTr("You can close this window: it goes on. Until now nothing was changed, so it can be stopped.") : qsTr("You can close this window: it goes on. Now it can't be stopped any more, and the computer waits for it before it turns off.") }
    }
    Repeater {
        model: sheet.active ? [] : sheet.job.steps ?? []
        Column {
            id: step
            required property var modelData
            width: parent.width
            spacing: 8
            readonly property var details: modelData.details ?? ({})
            Item {
                visible: (sheet.job.steps ?? []).length > 1
                width: parent.width
                height: Theme.px(20)
                Glyph { y: 2; size: Theme.px(16); name: step.modelData.result === "done" ? "check-circle" : "error"; color: step.modelData.result === "done" ? Theme.good : Theme.warning }
                Text { x: 8 + Theme.px(16); width: parent.width - x; height: parent.height; verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight; text: step.modelData.title + ": " + (step.modelData.result ? sheet.store.result(step.modelData.result) : qsTr("not started")); textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(13) }
            }
            Repeater {
                model: step.details.problems ?? []
                Note { required property var modelData; readonly property var said: sheet.store.problem(modelData.code, modelData.items ?? []); width: step.width; glyph: "error"; tint: sheet.tint; title: said.title; text: said.text }
            }
            Note { visible: step.modelData.result === "broken" && step.details.planned > 0; width: parent.width; glyph: "warning"; tint: Theme.danger; title: qsTr("%1 of %2 packages were changed").arg(step.details.changed ?? 0).arg(step.details.planned ?? 0); text: qsTr("The rest is as it was. Look for updates and update everything: that usually puts it right. If a file of a package could not be written, install that one again in a terminal: sudo pacman -S and its name.") }
            Note { visible: (step.details.errors ?? []).length > 0; width: parent.width; glyph: "warning"; tint: Theme.warning; title: qsTr("%n message(s) of the programs that ran", "", (step.details.errors ?? []).length); text: (step.details.errors ?? []).slice(0, 5).join("\n") }
            Note { visible: (step.details.newer ?? []).length > 0; width: parent.width; glyph: "description"; title: qsTr("New files of settings wait for you"); text: qsTr("You changed the settings of these, so yours were kept:") + "\n" + (step.details.newer ?? []).join("\n") }
        }
    }
    Note { visible: !sheet.active && sheet.job.restart === true; width: parent.width; glyph: "restart-alt"; tint: Theme.warning; title: qsTr("Restart the computer to finish the update"); text: qsTr("Until then, some things may not work, like plugging in a new device.") }
    Rectangle {
        visible: sheet.logged
        width: parent.width
        height: 220
        radius: 12
        color: Theme.field
        border.color: Theme.edge
        Flickable {
            id: lines
            anchors { fill: parent; margins: 10 }
            contentWidth: width
            contentHeight: text.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            onContentHeightChanged: contentY = Math.max(0, contentHeight - height)
            TextEdit { id: text; width: lines.width - 6; readOnly: true; selectByMouse: true; wrapMode: TextEdit.Wrap; textFormat: TextEdit.PlainText; text: sheet.store.log || qsTr("Nothing was written yet."); color: Theme.text; selectionColor: Qt.alpha(Theme.accent, 0.5); font { family: "monospace"; pixelSize: Theme.px(11) } Accessible.name: qsTr("The log") }
        }
        Thumb { list: lines }
        Timer { running: sheet.visible && sheet.logged && sheet.active; interval: 1000; repeat: true; onTriggered: sheet.store.readLog() }
    }
    buttons: [
        PillButton { primary: true; text: sheet.active ? qsTr("Let it go on") : qsTr("Done"); onClicked: sheet.dismiss() },
        PillButton { visible: sheet.active; enabled: sheet.job.stoppable === true; danger: true; glyph: "stop"; text: qsTr("Stop"); onClicked: sheet.store.tell("Stop") },
        PillButton { visible: !sheet.logged; glyph: "description"; text: qsTr("Show the log"); onClicked: sheet.logged = true }
    ]
}
