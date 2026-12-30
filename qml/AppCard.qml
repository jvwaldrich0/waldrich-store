// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// One app of a list or of the first page.
Item {
    id: card
    property var app: ({})
    property bool current: false
    property string note // instead of what it is
    signal clicked
    implicitHeight: Theme.px(88)
    Accessible.role: Accessible.Button
    Accessible.name: app?.name ?? ""
    Accessible.description: [app?.summary ?? "", state_.text].filter(t => t).join(". ")
    Accessible.onPressAction: clicked()
    Rectangle {
        anchors { fill: parent; margins: 4 }
        radius: 14
        color: area.pressed ? Theme.line : area.containsMouse ? Theme.hover : Theme.card
        border.width: card.current ? 2 : 1
        border.color: card.current ? Theme.accent : Theme.edge
        Behavior on color { ColorAnimation { duration: Theme.quick } }
        AppIcon { id: icon; x: 12; anchors.verticalCenter: parent.verticalCenter; size: 44; app: card.app }
        Column {
            anchors { left: icon.right; leftMargin: 12; right: parent.right; rightMargin: 12; verticalCenter: parent.verticalCenter }
            spacing: 2
            Item {
                width: parent.width
                height: name.height
                Text { id: name; width: Math.min(implicitWidth, parent.width - state_.width - (state_.visible ? 8 : 0)); elide: Text.ElideRight; text: card.app?.name ?? ""; textFormat: Text.PlainText; color: Theme.text; font { pixelSize: Theme.px(14); weight: Font.DemiBold } }
                Rectangle {
                    id: state_
                    readonly property string text: card.app?.update ? qsTr("Update") : card.app?.installed ? qsTr("Installed") : ""
                    visible: text !== ""
                    anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                    width: visible ? label.implicitWidth + 14 : 0
                    height: Theme.px(17)
                    radius: height / 2
                    color: Qt.alpha(card.app?.update ? Theme.accent : Theme.good, 0.16)
                    Text { textFormat: Text.PlainText; id: label; anchors.centerIn: parent; text: state_.text; color: card.app?.update ? Theme.accent : Theme.good; font { pixelSize: Theme.px(10); weight: Font.DemiBold } }
                }
            }
            Text { width: parent.width; elide: Text.ElideRight; wrapMode: Text.Wrap; maximumLineCount: 2; text: card.note || (card.app?.summary ?? ""); textFormat: Text.PlainText; color: Theme.dim; font.pixelSize: Theme.px(12) }
            Text { visible: text !== ""; width: parent.width; elide: Text.ElideRight; text: card.app?.from ?? ""; textFormat: Text.PlainText; color: Theme.faint; font.pixelSize: Theme.px(10) }
        }
        MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; onClicked: card.clicked() }
    }
}
