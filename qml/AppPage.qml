// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// One app: what it is, where it comes from, and what it may do here.
Flickable {
    id: page
    required property var app
    readonly property var store: app.store
    readonly property var it: store.page
    readonly property var sources: it.sources ?? []
    readonly property var source: sources[it.at] ?? ({})
    readonly property bool busy: store.state.job?.active === true
    readonly property bool wide: width > Theme.px(640)
    readonly property bool verified: it.verified === true && source.kind === "flatpak" // Flathub says it, about its own copy
    property bool whole: false // the text
    contentHeight: all.height + 24
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    readonly property string key: it.key ?? ""
    onKeyChanged: { whole = false; contentY = 0; }

    component Head: Text { textFormat: Text.PlainText; width: all.width; topPadding: 8; elide: Text.ElideRight; color: Theme.text; font { pixelSize: Theme.px(15); weight: Font.DemiBold } }
    component Fact: Column {
        id: fact
        property string name
        property string value
        visible: value !== ""
        width: Math.floor(all.width / Math.max(2, Math.floor(all.width / Theme.px(170)))) - 4
        spacing: 2
        Text { textFormat: Text.PlainText; width: parent.width; elide: Text.ElideRight; text: fact.name; color: Theme.dim; font.pixelSize: Theme.px(11) }
        Text { width: parent.width - 8; wrapMode: Text.Wrap; maximumLineCount: 3; elide: Text.ElideRight; text: fact.value; textFormat: Text.PlainText; color: Theme.text; font.pixelSize: Theme.px(13) }
    }
    function act() { // Ctrl+Enter
        if (busy || !source.key)
            return;
        if (!source.installed)
            store.install(source.key);
        else if (source.update)
            update();
    }
    function update() { source.kind === "arch" ? store.updateSystem() : store.updateFlatpak(source.installation, source.name); }
    function drop() { if (!busy && source.installed) store.remove(source.key); }

    Column {
        id: all
        width: page.width - 12
        spacing: 14
        Item { // the title
            width: parent.width
            height: Math.max(icon.height, words.height) + (page.wide ? 0 : buttons.height + 12)
            AppIcon { id: icon; size: page.wide ? 84 : 60; app: page.it }
            Column {
                id: words
                anchors { left: icon.right; leftMargin: 18; right: parent.right; rightMargin: page.wide ? buttons.width + 16 : 0 }
                y: Math.max(0, (icon.height - height) / 2)
                spacing: 4
                Text { width: parent.width; wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight; text: page.it.name ?? ""; textFormat: Text.PlainText; color: Theme.text; font { pixelSize: Theme.px(page.wide ? 24 : 19); weight: Font.Bold } }
                Text { width: parent.width; wrapMode: Text.Wrap; maximumLineCount: 3; elide: Text.ElideRight; text: page.it.summary ?? ""; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(14) }
                Row {
                    visible: (page.it.developer ?? "") !== ""
                    spacing: 5
                    Glyph { visible: page.verified; anchors.verticalCenter: parent.verticalCenter; size: Theme.px(14); name: "verified"; color: Theme.accent }
                    Text { width: Math.min(implicitWidth, words.width - 10 - Theme.px(14)); elide: Text.ElideRight; text: page.verified ? qsTr("%1, published by themselves").arg(page.it.developer) : page.it.developer ?? ""; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(12) }
                }
            }
            Row {
                id: buttons
                x: page.wide ? parent.width - width : 0
                y: page.wide ? (Math.max(icon.height, words.height) - height) / 2 : parent.height - height
                spacing: 8
                PillButton { visible: page.source.installed === true && page.it.kind === "app" && ((page.it.launch ?? "") !== "" || page.source.kind === "flatpak"); glyph: "play-arrow"; text: qsTr("Open"); onClicked: if (!page.store.launch(page.it.key)) page.app.toast(qsTr("It has no entry in the applications menu."), "info") }
                PillButton { visible: page.source.installed === true; enabled: !page.busy; danger: true; glyph: "delete"; text: qsTr("Remove"); onClicked: page.drop() }
                PillButton { visible: page.source.installed === true && page.source.update === true; enabled: !page.busy; primary: true; glyph: "update"; text: qsTr("Update"); onClicked: page.update() }
                PillButton { visible: page.source.installed === false; enabled: !page.busy; primary: true; glyph: "download"; text: qsTr("Install"); onClicked: page.act() }
            }
        }
        Note { visible: page.it.gone === true; width: parent.width; glyph: "error"; tint: Theme.warning; title: qsTr("No source has it any more"); text: qsTr("Look for updates, so that the list of apps is read again.") }
        Note { visible: (page.source.end ?? "") !== ""; width: parent.width; glyph: "warning"; tint: Theme.warning; title: qsTr("Nobody looks after it any more"); text: page.source.end ?? "" }

        Column { // where it comes from
            visible: page.sources.length > 1
            width: parent.width
            spacing: 6
            Head { text: qsTr("Where it comes from") }
            Repeater {
                model: page.sources.length > 1 ? page.sources : []
                Rectangle {
                    id: one
                    required property var modelData
                    required property int index
                    readonly property bool on: index === page.it.at
                    width: parent.width
                    height: Theme.px(46)
                    radius: 12
                    color: on ? Qt.alpha(Theme.accent, 0.14) : over.containsMouse ? Theme.hover : Theme.card
                    border.width: activeFocus ? 2 : 1
                    border.color: activeFocus || on ? Theme.accent : Theme.edge
                    activeFocusOnTab: true
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: modelData.label + ", " + modelData.note + ", " + modelData.version
                    Accessible.checked: on
                    Accessible.onPressAction: page.store.source(index)
                    Keys.onSpacePressed: page.store.source(index)
                    Keys.onReturnPressed: page.store.source(index)
                    Glyph { x: 13; anchors.verticalCenter: parent.verticalCenter; size: Theme.px(18); name: one.modelData.kind === "arch" ? "account-tree" : "box"; color: one.on ? Theme.accent : Theme.dim }
                    Column {
                        anchors { left: parent.left; leftMargin: 24 + Theme.px(18); right: right.left; rightMargin: 8; verticalCenter: parent.verticalCenter }
                        Text { width: parent.width; elide: Text.ElideRight; text: one.modelData.label; textFormat: Text.PlainText; color: Theme.text; font { pixelSize: Theme.px(13); weight: Font.Medium } }
                        Text { width: parent.width; elide: Text.ElideRight; text: one.modelData.note; textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(11) }
                    }
                    Text { id: right; anchors { right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter } width: Math.min(implicitWidth, one.width * 0.45); elide: Text.ElideRight; readonly property string mine: one.modelData.mine || one.modelData.version; text: !one.modelData.installed ? one.modelData.version : qsTr("Installed") + (mine ? " · " + mine : "") + (mine !== one.modelData.version ? " → " + one.modelData.version : ""); textFormat: Text.PlainText; color: one.modelData.installed ? Theme.good : Theme.dim; font.pixelSize: Theme.px(12) }
                    MouseArea { id: over; anchors.fill: parent; hoverEnabled: true; onClicked: page.store.source(one.index) }
                }
            }
        }
        Column { // the pictures
            visible: pictures.count > 0
            width: parent.width
            spacing: 6
            ListView {
                id: pictures
                width: parent.width
                height: Math.min(300, width * 0.52)
                orientation: ListView.Horizontal
                spacing: 10
                clip: true
                activeFocusOnTab: true
                keyNavigationEnabled: true
                boundsBehavior: Flickable.StopAtBounds
                highlightMoveDuration: Theme.slow
                model: page.it.pictures ?? []
                Keys.onReturnPressed: page.app.picture(currentIndex)
                delegate: Rectangle {
                    id: frame
                    required property var modelData
                    required property int index
                    width: picture.status === Image.Ready ? Math.max(120, Math.min(pictures.width, height * picture.implicitWidth / Math.max(1, picture.implicitHeight))) : height * 1.6
                    height: pictures.height
                    radius: 12
                    color: Theme.card
                    border.width: pictures.activeFocus && ListView.isCurrentItem ? 2 : 1
                    border.color: pictures.activeFocus && ListView.isCurrentItem ? Theme.accent : Theme.edge
                    Accessible.role: Accessible.Graphic
                    Accessible.name: modelData.text || qsTr("Picture %1").arg(index + 1)
                    Image { id: picture; anchors { fill: parent; margins: 2 } asynchronous: true; mipmap: true; fillMode: Image.PreserveAspectFit; sourceSize.height: 900; source: frame.modelData.small; opacity: status === Image.Ready ? 1 : 0; Behavior on opacity { NumberAnimation { duration: Theme.slow } } }
                    Glyph { visible: picture.status !== Image.Ready; anchors.centerIn: parent; size: Theme.px(28); name: frame.modelData.failed || picture.status === Image.Error ? "error" : "refresh"; color: Theme.faint }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: { pictures.currentIndex = frame.index; page.app.picture(frame.index); } }
                }
            }
            Thumb { list: pictures; flat: true }
            Text { width: parent.width; topPadding: 6; elide: Text.ElideRight; text: qsTr("The pictures were read from %1 now, because this page is open.").arg([...new Set((page.it.pictures ?? []).map(p => p.host))].join(", ")); textFormat: Text.PlainText; color: Theme.faint; font.pixelSize: Theme.px(11) }
        }
        Column { // the text
            visible: (page.it.blocks ?? []).length > 0
            width: parent.width
            spacing: 8
            Blocks { id: text; width: parent.width; lines: page.it.blocks ?? []; most: page.whole ? 0 : 6 }
            PillButton { visible: text.cut; implicitHeight: Theme.px(28); text: qsTr("Read all of it"); onClicked: page.whole = true }
        }
        Flow { // the facts
            width: parent.width
            spacing: 4
            Fact { name: qsTr("Version"); value: page.source.installed && page.source.mine && page.source.mine !== page.source.version ? qsTr("%1, and %2 is new").arg(page.source.mine).arg(page.source.version) : page.source.version ?? "" }
            Fact { name: qsTr("Download"); value: page.source.installed || !(page.source.download > 0) ? "" : page.store.size(page.source.download) }
            Fact { name: qsTr("Room on the disk"); value: page.source.size > 0 ? page.store.size(page.source.size) : "" }
            Fact { name: qsTr("Licence"); value: page.it.license || page.source.license || qsTr("Not said") }
            Fact { name: page.source.kind === "arch" ? qsTr("Package") : qsTr("App id"); value: page.source.kind === "arch" ? page.source.name + (page.source.note ? " (" + page.source.note + ")" : "") : (page.source.name ?? "").split("/")[1] ?? "" }
            Fact { name: qsTr("Packaged by"); value: page.source.packager ?? "" }
            Fact { name: qsTr("Built"); value: page.source.built > 0 ? page.store.date(page.source.built) : "" }
        }
        Column { // what it may do
            visible: page.source.kind === "flatpak"
            width: parent.width
            spacing: 6
            Head { text: qsTr("What it may reach") }
            Text { width: parent.width; wrapMode: Text.Wrap; text: page.source.learnt !== true ? qsTr("Asking the source…") : !page.source.known ? qsTr("The source doesn't answer, so nobody knows. %1").arg(page.source.problem ?? "") : (page.source.permissions ?? []).length === 0 ? qsTr("Nothing outside of its own box.") : qsTr("It runs in a box of its own. Out of it, it has:"); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(12) }
            Repeater {
                model: page.source.permissions ?? []
                Row {
                    id: right_
                    required property var modelData
                    readonly property color tint: modelData.weight === 2 ? Theme.warning : modelData.weight === 1 ? Theme.text : Theme.dim
                    width: parent.width
                    spacing: 9
                    Glyph { size: Theme.px(16); name: right_.modelData.glyph; color: right_.tint }
                    Text { width: parent.width - 10 - Theme.px(16); wrapMode: Text.Wrap; text: right_.modelData.text; textFormat: Text.PlainText; color: right_.tint; font.pixelSize: Theme.px(13) }
                }
            }
        }
        Text { textFormat: Text.PlainText; visible: page.source.kind === "arch" && page.source.note !== ""; width: parent.width; wrapMode: Text.Wrap; text: qsTr("Packages of Arch aren't in a box: an app can do what you can do. They are built and signed by the packagers of Arch."); color: Theme.dim; font.pixelSize: Theme.px(12) }
        Column { // what goes with it
            visible: (page.source.optional ?? []).length > 0
            width: parent.width
            spacing: 4
            Head { text: qsTr("Goes well with it") }
            Repeater {
                model: (page.source.optional ?? []).slice(0, 30)
                Text { required property var modelData; width: parent.width; wrapMode: Text.Wrap; text: (modelData.there ? "✓ " : "") + modelData.name + (modelData.text ? " — " + modelData.text : ""); textFormat: Text.PlainText; color: modelData.there ? Theme.good : Theme.dim; font.pixelSize: Theme.px(12) }
            }
        }
        Text { visible: (page.source.needed ?? []).length > 0; width: parent.width; wrapMode: Text.Wrap; maximumLineCount: 4; elide: Text.ElideRight; text: qsTr("Needed by: %1").arg((page.source.needed ?? []).join(", ")); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(12) }
        Column {
            visible: (page.it.news ?? []).length > 0 && (page.it.news[0]?.blocks ?? []).length > 0
            width: parent.width
            spacing: 6
            Head { text: qsTr("New in %1").arg(page.it.news?.[0]?.version ?? "") }
            Blocks { width: parent.width; lines: page.it.news?.[0]?.blocks ?? []; most: 12 }
        }
        Flow { // links say where they go
            visible: (page.it.links ?? []).length > 0
            width: parent.width
            spacing: 8
            Repeater {
                model: page.it.links ?? []
                PillButton { required property var modelData; implicitHeight: Theme.px(28); glyph: "open-in-new"; text: modelData.name; Accessible.description: modelData.host; onClicked: page.app.visit(modelData.address) }
            }
        }
    }
    Thumb { list: page }
}
