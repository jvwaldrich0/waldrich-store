// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Window

Window {
    id: window
    required property var store // Store
    property string view: "browse" // or "group", "search", "installed", "updates", "aur"
    readonly property bool paged: (store.page.key ?? "") !== "" // an app is open over it
    property string group
    property string words // that are searched for
    property string heading: qsTr("Discover apps")
    property string before: "browse" // where the search began
    property bool packages: false // installed ones that aren't apps too
    property string sort: "name"
    readonly property bool awake: visibility !== Window.Minimized && visibility !== Window.Hidden
    readonly property bool filled: visibility === Window.Maximized || visibility === Window.FullScreen
    readonly property bool compact: width < Theme.px(760) // the side comes over it
    readonly property int sideWidth: compact ? 0 : Theme.px(222)
    readonly property bool sheetOpen: [preferences, reviewing, working, question, picker, drawer, pictures].some(s => s.open)
    // what Arch wrote since everything was updated here the last time, and not older than three months
    readonly property var freshNews: (store.news.items ?? []).filter(n => n.at > Math.max(store.updates.last ?? 0, Date.now() / 1000 - 90 * 86400))

    flags: Qt.Window | Qt.FramelessWindowHint
    color: "transparent"
    title: (paged ? store.page.name ?? "" : heading) + " — Store"
    width: 1120
    height: 760
    minimumWidth: Math.max(340, Theme.px(340))
    minimumHeight: 480
    visible: true

    function come(page) {
        visibility === Window.Minimized ? showNormal() : show();
        raise();
        requestActivate();
        if (page === "updates")
            showUpdates();
        else if (page === "installed")
            showInstalled();
        else if (page === "job")
            showJob();
        else if (page.startsWith("?")) {
            find.text = page.slice(1);
            search(find.text);
        }
    }
    // ---- Where it is
    function go(view, heading) { drawer.open = false; store.close(); window.view = view; window.heading = heading; if (view !== "search") find.text = ""; rest(); }
    function browse() { go("browse", qsTr("Discover apps")); }
    function showGroup(id, name) { group = id; go("group", name); store.group(id); top(); }
    function showInstalled() { go("installed", qsTr("Installed")); listInstalled(packages, sort); top(); }
    function listInstalled(packages, sort) { window.packages = packages; window.sort = sort; store.installed(view === "installed" ? find.text : "", sort, packages); }
    function showUpdates() { go("updates", qsTr("Updates")); store.readNews(); }
    function showAur(words) { go("aur", qsTr("From the AUR")); store.searchAur(words); }
    function askAur() { go("aur", qsTr("From the AUR")); store.askAur(); }
    function search(text) {
        if (view === "installed" && !paged)
            return listInstalled(packages, sort);
        if (text.trim() === "") {
            if (view === "search")
                browse();
            return;
        }
        store.close();
        words = text.trim();
        view = "search";
        heading = qsTr("Search");
        store.search(text);
        top();
    }
    function top() { if (lists.item) { lists.item.list.positionViewAtBeginning(); lists.item.list.currentIndex = 0; } }
    function open(key) { store.open(key); rest(); }
    function back() {
        if (paged)
            store.close();
        else if (view === "aur" && store.aur.open)
            store.closeAur();
        else if (view !== "browse")
            browse();
        rest();
    }
    function check() { store.tell("Check", [false]); if (view === "updates") store.readNews(); }
    function rest() { (paged ? page.item : view === "browse" ? home : view === "updates" ? news.item : view === "aur" ? strangers.item : lists.item?.list)?.forceActiveFocus(); }
    function showJob() { drawer.open = false; working.open = true; }
    function toast(text, glyph, action, run) { note.show(text, glyph, action, run); }
    function menu(all, current, at) { picker.show(all, current, i => all[i].act(), at); }
    function picture(i) { pictures.show(i); }
    function visit(address) {
        question.ask(qsTr("Open this address?"), address, [{ name: qsTr("Open %1 in the browser").arg(store.host(address)), glyph: "open-in-new", act: () => { if (!store.visit(address)) toast(qsTr("It isn't an address of the web."), "error"); } }, { name: qsTr("Copy the address"), glyph: "content-copy", act: () => store.copy(address) }], "open-in-new");
    }
    function build(name) {
        question.ask(qsTr("Build %1?").arg(name), qsTr("It was written by somebody whom neither Arch Linux nor Waldrich Store checked. Its script runs with your rights, and what it installs can do everything. Go on only when you read it, and understand it."), [{ name: qsTr("I read it: open the terminal"), note: store.paru(name), glyph: "terminal", danger: true, act: () => { if (!store.terminal(name)) toast(qsTr("The terminal didn't start."), "error"); } }], "warning");
    }
    function stage(job) {
        if (job.asking)
            return qsTr("Waiting for your password");
        return ({ preparing: qsTr("Getting ready"), downloading: qsTr("Downloading"), checking: qsTr("Checking"), changing: qsTr("Changing the packages"), finishing: qsTr("Finishing") })[job.stage] ?? "";
    }

    Component.onCompleted: rest()
    Connections {
        target: window.store
        function onRefused(title, text) { question.ask(title, text, [], "error"); }
        function onStateChanged() {
            const job = window.store.state.job ?? ({}), was = window.wasActive;
            window.wasActive = job.active === true;
            if (window.wasActive && !was)
                working.open = true;
            else if (was && !window.wasActive && !working.open)
                window.toast(window.store.state.title + ": " + window.store.result(job.result), job.result === "done" ? "check-circle" : "error", qsTr("Details"), () => window.showJob());
        }
    }
    property bool wasActive: store.state.job?.active === true
    Frame { id: frame; window: window; radius: 12 }

    component Key: Shortcut { enabled: !window.sheetOpen }
    Shortcut { sequences: [StandardKey.Quit, StandardKey.Close]; onActivated: window.close() }
    Key { sequence: "Ctrl+1"; onActivated: window.browse() }
    Key { sequence: "Ctrl+2"; onActivated: window.showInstalled() }
    Key { sequence: "Ctrl+3"; onActivated: window.showUpdates() }
    Key { sequences: [StandardKey.Find, "Ctrl+K"]; onActivated: find.input.forceActiveFocus() }
    Key { sequences: [StandardKey.Refresh]; onActivated: window.check() }
    Key { sequences: ["Alt+Left", StandardKey.Back]; onActivated: window.back() }
    Key { sequence: "Ctrl+Return"; onActivated: if (window.paged) page.item.act(); else if (window.view === "updates" && window.store.updates.count > 0) window.store.updateAll() }
    Key { sequences: [StandardKey.Delete]; enabled: !window.sheetOpen && window.paged && !find.input.activeFocus; onActivated: page.item.drop() }
    Key { sequence: "Ctrl+J"; onActivated: window.showJob() }
    Key { sequence: "Ctrl+,"; onActivated: preferences.open = true }
    Key { sequence: "Escape"; onActivated: find.input.activeFocus && find.text ? (find.text = "", window.search("")) : window.paged || window.view === "aur" ? window.back() : window.rest() }

    Rectangle {
        anchors.fill: parent
        radius: window.filled ? 0 : 12
        color: Theme.glass(frame.blur)
        border.width: window.filled ? 0 : 1
        border.color: Theme.dark ? Qt.rgba(1, 1, 1, 0.13) : Qt.rgba(0, 0, 0, 0.1)
    }
    Rectangle {
        visible: !window.compact
        anchors { left: parent.left; top: parent.top; bottom: parent.bottom; margins: window.filled ? 0 : 1 }
        width: window.sideWidth - 1
        topLeftRadius: window.filled ? 0 : 11
        bottomLeftRadius: topLeftRadius
        color: Theme.side()
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: Theme.line }
    }
    MouseArea { // any empty spot moves the window
        anchors.fill: parent
        property point from
        onPressed: mouse => { from = Qt.point(mouse.x, mouse.y); window.rest(); }
        onPositionChanged: mouse => {
            if (pressed && Math.hypot(mouse.x - from.x, mouse.y - from.y) > 5)
                window.startSystemMove();
        }
        onDoubleClicked: mouse => {
            if (mouse.y < 48)
                window.filled ? window.showNormal() : window.showMaximized();
        }
    }
    Loader { // beside
        id: beside
        active: !window.compact
        enabled: !window.sheetOpen // or Tab would leave the sheet
        anchors { left: parent.left; leftMargin: 10; top: parent.top; topMargin: 33 + bar.height / 2; bottom: parent.bottom; bottomMargin: 12 }
        width: window.sideWidth - 20
        sourceComponent: Side { app: window }
    }

    Item {
        id: main
        enabled: !window.sheetOpen
        anchors { fill: parent; leftMargin: window.sideWidth + (window.compact ? 10 : 14); rightMargin: window.compact ? 10 : 12; topMargin: 12; bottomMargin: 10 }
        Item { // where it is
            id: bar
            width: parent.width
            height: Theme.px(34)
            GlyphButton { id: backwards; visible: window.paged || window.view === "aur"; x: window.compact ? 74 : 0; y: 2; width: visible ? implicitWidth : 0; glyph: "arrow-back"; label: qsTr("Back"); onClicked: window.back() }
            Text { id: heading_; visible: !window.compact; anchors { left: backwards.right; leftMargin: 6; right: find.left; rightMargin: 12 } height: Theme.px(32); verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight; text: window.paged ? "" : window.heading; textFormat: Text.PlainText; color: Theme.text; font { pixelSize: Theme.px(17); weight: Font.DemiBold } }
            TextBox {
                id: find
                anchors { right: tools.left; rightMargin: 8 }
                width: window.compact ? tools.x - 8 - backwards.x - backwards.width - 6 : Math.min(Theme.px(340), main.width * 0.45)
                height: Theme.px(32)
                radius: height / 2
                room: text ? Theme.px(22) : 0
                atRight: false
                label: ""
                input.leftPadding: 6 + Theme.px(16)
                hint: window.view === "installed" && !window.paged ? qsTr("Search what is installed") : qsTr("Search for apps and packages")
                onEdited: soon.restart()
                onAccepted: { soon.stop(); window.search(text); window.rest(); }
                input.Keys.onDownPressed: window.rest()
                Glyph { x: 11; anchors.verticalCenter: parent.verticalCenter; size: Theme.px(16); name: "search"; color: Theme.dim }
                GlyphButton { visible: find.text !== ""; anchors { right: parent.right; rightMargin: 3; verticalCenter: parent.verticalCenter } implicitWidth: Theme.px(26); implicitHeight: Theme.px(26); size: 14; glyph: "close"; label: qsTr("Clear"); onClicked: { find.text = ""; window.search(""); } }
                Timer { id: soon; interval: 40; onTriggered: window.search(find.text) }
            }
            Row {
                id: tools
                anchors.right: parent.right
                y: 2
                spacing: 2
                GlyphButton { visible: window.compact; glyph: "apps"; label: qsTr("Places"); onClicked: drawer.open = true }
                GlyphButton { glyph: "settings"; label: qsTr("Preferences"); onClicked: preferences.open = true }
            }
        }
        Item {
            anchors { fill: parent; topMargin: bar.height + 12 }
            BrowsePage { id: home; app: window; anchors.fill: parent; visible: window.view === "browse" && !window.paged }
            Loader { id: lists; anchors.fill: parent; active: ["group", "search", "installed"].includes(window.view) || item; visible: ["group", "search", "installed"].includes(window.view) && !window.paged; sourceComponent: ListPage { app: window } }
            Loader { id: news; anchors.fill: parent; active: window.view === "updates" || item; visible: window.view === "updates" && !window.paged; sourceComponent: UpdatesPage { app: window } }
            Loader { id: strangers; anchors.fill: parent; active: window.view === "aur" || item; visible: window.view === "aur" && !window.paged; sourceComponent: AurPage { app: window } }
            Loader { id: page; anchors.fill: parent; active: window.paged || item; visible: window.paged; sourceComponent: AppPage { app: window } }
            Empty { shown: !window.store.ready; y: 140; glyph: "storefront"; text: qsTr("Reading the list of apps for the first time. This takes some seconds.") }
        }
    }
    WindowButtons { x: 18; y: 0.5 + bar.height / 2; window: window }

    Item { // the side over a narrow window
        id: drawer
        property bool open: false
        property real shown: open ? 1 : 0
        Behavior on shown { NumberAnimation { duration: Theme.calm; easing.type: Easing.OutCubic } }
        anchors.fill: parent
        visible: shown > 0
        z: 5
        onOpenChanged: open ? Qt.callLater(() => over.item?.forceActiveFocus()) : window.rest()
        Keys.onEscapePressed: open = false
        Connections { target: window; function onCompactChanged() { drawer.open = false; } }
        MouseArea { anchors.fill: parent; hoverEnabled: true; onClicked: drawer.open = false; onWheel: {} }
        Rectangle { anchors.fill: parent; radius: window.filled ? 0 : 12; color: Theme.dark ? Qt.rgba(0, 0, 0, 0.5) : Qt.rgba(0, 0, 0, 0.24); opacity: drawer.shown }
        Rectangle {
            x: parent.width - width * drawer.shown - 8
            y: 8
            width: Math.min(parent.width - 16, Theme.px(262))
            height: parent.height - 16
            radius: 16
            opacity: drawer.shown
            color: Theme.sheet
            border.color: Theme.line
            MouseArea { anchors.fill: parent }
            Loader { id: over; active: drawer.visible; anchors { fill: parent; margins: 12 } sourceComponent: Side { app: window } }
        }
    }
    Toast { id: note; z: 60; lift: 66 }
    PreferencesSheet { id: preferences; app: window; z: 10 }
    ReviewSheet { id: reviewing; app: window; z: 20 }
    JobSheet { id: working; app: window; z: 21 }
    PictureView { id: pictures; app: window }
    AskSheet { id: question; app: window }
    Picker { id: picker; onClosed: if (!drawer.open) window.rest() }

    Repeater { // the edges resize the window
        model: window.filled ? [] : [Qt.TopEdge, Qt.BottomEdge, Qt.LeftEdge, Qt.RightEdge, Qt.TopEdge | Qt.LeftEdge, Qt.TopEdge | Qt.RightEdge, Qt.BottomEdge | Qt.LeftEdge, Qt.BottomEdge | Qt.RightEdge]
        MouseArea {
            required property int modelData
            readonly property bool atLeft: modelData & Qt.LeftEdge
            readonly property bool atRight: modelData & Qt.RightEdge
            readonly property bool atTop: modelData & Qt.TopEdge
            readonly property bool atBottom: modelData & Qt.BottomEdge
            readonly property bool corner: (atLeft || atRight) && (atTop || atBottom)
            readonly property int thick: corner ? 10 : 5
            x: atRight ? window.width - thick : atLeft ? 0 : 10
            y: atBottom ? window.height - thick : atTop ? 0 : 10
            width: atLeft || atRight ? thick : window.width - 20
            height: atTop || atBottom ? thick : window.height - 20
            cursorShape: !corner ? (atLeft || atRight ? Qt.SizeHorCursor : Qt.SizeVerCursor) : atLeft === atTop ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
            onPressed: window.startSystemResize(modelData)
        }
    }
}
