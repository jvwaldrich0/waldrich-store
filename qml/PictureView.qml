// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// A picture of the page, as large as the window.
Rectangle {
    id: view
    required property var app
    readonly property var all: app.store.page.pictures ?? []
    property int at: 0
    property bool open: false
    readonly property var one: all[at] ?? ({})
    anchors.fill: parent
    z: 30
    radius: app.filled ? 0 : 12
    color: Qt.rgba(0, 0, 0, 0.88)
    visible: opacity > 0
    opacity: open ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.calm } }
    function show(at) { view.at = at; open = true; app.store.enlarge(at); forceActiveFocus(); }
    function hide() { open = false; app.rest(); }
    function go(by) { at = Math.max(0, Math.min(all.length - 1, at + by)); app.store.enlarge(at); }
    Keys.onEscapePressed: hide()
    Keys.onReturnPressed: hide()
    Keys.onSpacePressed: hide()
    Keys.onLeftPressed: go(-1)
    Keys.onRightPressed: go(1)
    Accessible.role: Accessible.Dialog
    Accessible.name: one.text || qsTr("Picture %1").arg(at + 1)
    MouseArea { anchors.fill: parent; hoverEnabled: true; onClicked: view.hide(); onWheel: wheel => view.go(wheel.angleDelta.y > 0 ? -1 : 1) }
    Image { anchors { fill: parent; margins: 40; bottomMargin: 64 } asynchronous: true; mipmap: true; fillMode: Image.PreserveAspectFit; source: view.visible ? view.one.large || (view.one.small ?? "") : "" }
    Text { anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 24 } horizontalAlignment: Text.AlignHCenter; elide: Text.ElideRight; text: (view.one.text ? view.one.text + "  ·  " : "") + (view.at + 1) + " / " + view.all.length; textFormat: Text.PlainText; color: "#f5f5f7"; font.pixelSize: Theme.px(13) }
}
