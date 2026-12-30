// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// Chosen or not.
Rectangle {
    id: tick
    property bool on: false
    property bool some: false // a part of what it stands for
    property string label
    signal toggled(bool on)
    implicitWidth: Theme.px(20)
    implicitHeight: Theme.px(20)
    radius: 6
    opacity: enabled ? 1 : 0.35
    color: on || some ? Theme.accent : Theme.field
    border.width: activeFocus ? 2 : on || some ? 0 : 1.5
    border.color: activeFocus ? Theme.text : Theme.faint
    activeFocusOnTab: true
    Behavior on color { ColorAnimation { duration: Theme.quick } }
    Accessible.role: Accessible.CheckBox
    Accessible.name: label
    Accessible.checked: on
    Accessible.onPressAction: toggled(!on)
    Keys.onSpacePressed: toggled(!on)
    Glyph { anchors.centerIn: parent; visible: tick.on; name: "check"; size: Theme.px(15); color: Theme.accentText }
    Rectangle { anchors.centerIn: parent; visible: tick.some && !tick.on; width: Theme.px(10); height: 2; radius: 1; color: Theme.accentText }
    MouseArea { anchors { fill: parent; margins: -8 } onClicked: tick.toggled(!tick.on) }
}
