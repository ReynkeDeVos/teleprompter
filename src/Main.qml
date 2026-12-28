import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtCore
import QtWebEngine

ApplicationWindow {
    id: win
    width: 1120
    height: 800
    minimumWidth: 380
    minimumHeight: 280
    visible: true
    title: filename ? filename + " — Teleprompter" : "Teleprompter"
    font.family: "Inter"
    readonly property string filename: backend.path.split("/").pop()
    readonly property int tabIndex: backend.tabs.indexOf(backend.path)
    function cycleTab(step) {
        const count = backend.tabs.length
        if (count) backend.selectTab(tabIndex < 0 ? 0 : (tabIndex + count + step) % count)
    }
    readonly property var reader: preview.item || page
    readonly property bool reading: visibility === Window.FullScreen
    readonly property bool overlayTree: compact || reading
    readonly property bool compact: width < 720
    readonly property bool overlayChapters: overlayTree || (panel.visible && width < 880)
    property Item themePreview: null
    readonly property int themeMode: themePreview ? themePreview.mode : prefs.mode
    readonly property string activeTheme: themePreview ? themePreview.slug : prefs.omarchyTheme
    onActiveThemeChanged: theme.select(activeTheme)
    readonly property bool vscode: themeMode !== 0
    readonly property string pinnedTheme: theme.installed.includes(prefs.omarchyTheme) ? prefs.omarchyTheme : ""
    function themeName(slug) {
        return slug.split("-").map(word => word.charAt(0).toUpperCase() + word.slice(1)).join(" ")
    }
    readonly property bool light: vscode ? themeMode === 2 : theme.light
    readonly property var ink: !vscode ? theme.colors : light
        ? ({background:"#ffffff", foreground:"#202020", accent:"#0069cc", red:"#ad0707",
            blue:"#0550ae", cyan:"#116329", green:"#0a3069", magenta:"#cf222e", yellow:"#953800", orange:"#0550ae"})
        : ({background:"#121314", foreground:"#BBBEBF", accent:"#48A0C7", red:"#f48771",
            blue:"#79c0ff", cyan:"#7ee787", green:"#a5d6ff", magenta:"#ff7b72", yellow:"#ffa657", orange:"#79c0ff"})
    readonly property color fg: vscode && !light ? "#bfbfbf" : ink.foreground
    readonly property color accent: ink.accent
    readonly property color soft: vscode ? (light ? "#606060" : "#8c8c8c") : Qt.alpha(fg, .76)
    readonly property color line: vscode ? (light ? "#f0f1f2" : "#2a2b2c") : Qt.alpha(fg, .13)
    readonly property color hover: vscode ? (light ? "#14000000" : "#14ffffff") : Qt.alpha(fg, .08)
    readonly property color side: vscode ? (light ? "#fafafd" : "#191a1b") : Qt.tint(color, Qt.rgba(0,0,0,light ? .035 : .14))
    color: ink.background
    Material.theme: light ? Material.Light : Material.Dark
    Material.accent: accent
    Material.background: color
    Material.foreground: fg

    Settings {
        id: prefs
        objectName: "preferences"
        property int mode: 0
        property bool sidebar: true
        property bool autoHide: true
        property bool formatPreview: false
        property string textFont: ""
        property string codeFont: ""
        // Append new keys last. Qt saves all current values at the first missing key.
        property string omarchyTheme: ""
        property int treeWidth: 0
        property int chapterWidth: 0
    }
    property bool drawer: false
    onOverlayTreeChanged: if (!overlayTree) drawer = false
    function toggleTree() {
        if (overlayTree) drawer = !drawer
        else prefs.sidebar = !prefs.sidebar
        if (!panel.visible) surface.forceActiveFocus()
    }
    function toggleZen() {
        header.revealed = true
        prefs.autoHide = !prefs.autoHide
    }
    function fullscreen() {
        if (visibility === Window.FullScreen) showNormal()
        else showFullScreen()
        drawer = false
    }
    function zoom(delta) { backend.zoom += delta }
    function jump(amount) { reader.runJavaScript("scrollBy(0, innerHeight * " + amount + ")", 1) }
    Component.onCompleted: {
        backend.trackAlt(win)
        if (!backend.path) revealTree()
    }
    // The WebEngine renderer runs in another process. Flush its last scroll before closing.
    property bool finishing: false
    onClosing: event => {
        if (finishing || !page.ready) return
        event.accepted = false
        finishing = true
        saveDelay.stop()
        closeTimeout.start()
        page.savePositions(true)
    }
    Timer { id: closeTimeout; interval: 1000; onTriggered: win.close() }
    Timer { id: saveDelay; interval: 500; onTriggered: page.savePositions() }

    function revealTree() {
        if (overlayTree) drawer = true
        else prefs.sidebar = true
    }
    function toggleChapters() {
        drawer = false
        backend.chaptersOpen = !backend.chaptersOpen
    }
    function focusTree() {
        revealTree()
        tree.forceActiveFocus()
        if (tree.currentRow < 0) tree.moveTo(0)
    }
    function focusDocument() {
        drawer = false
        surface.forceActiveFocus()
    }
    Shortcut { sequence: "F6"; onActivated: tree.activeFocus ? win.focusDocument() : win.focusTree() }
    Shortcut { sequences: ["Ctrl+Shift+E", "Ctrl+H"]; onActivated: win.focusTree() }
    Shortcut { sequence: "Ctrl+L"; onActivated: win.focusDocument() }
    Instantiator {
        id: tabShortcuts
        model: 9
        delegate: Shortcut {
            required property int index
            sequence: "Alt+" + (index + 1)
            onActivated: backend.selectTab(index)
        }
    }
    Shortcut { sequences: ["Ctrl+Tab", "Ctrl+PgDown", "Shift+L", "], B"]; onActivated: win.cycleTab(1) }
    Shortcut { sequences: ["Ctrl+Shift+Tab", "Ctrl+PgUp", "Shift+H", "[, B"]; onActivated: win.cycleTab(-1) }
    Shortcut { sequence: "Ctrl+W"; onActivated: backend.closeTab(win.tabIndex) }
    Shortcut { sequence: "Ctrl+O"; onActivated: backend.pick(false) }
    Shortcut { sequence: "Ctrl+Shift+O"; onActivated: backend.pick(true) }
    Shortcut { sequence: "Ctrl+B"; onActivated: win.toggleTree() }
    Shortcut { sequence: "Ctrl+Shift+B"; enabled: chapterList.count > 0; onActivated: win.toggleChapters() }
    Shortcut { sequence: "Alt+Left"; enabled: panel.visible; onActivated: panel.moveEdge(-24) }
    Shortcut { sequence: "Alt+Right"; enabled: panel.visible; onActivated: panel.moveEdge(24) }
    Shortcut { sequence: "Alt+Shift+Left"; enabled: chapterPanel.visible; onActivated: chapterPanel.moveEdge(-24) }
    Shortcut { sequence: "Alt+Shift+Right"; enabled: chapterPanel.visible; onActivated: chapterPanel.moveEdge(24) }
    Shortcut { sequence: "Ctrl+,"; enabled: !win.reading; onActivated: options.open() }
    Shortcut {
        sequences: ["Ctrl+C", "Meta+C"]
        enabled: reader.visible && !findBar.visible && !fonts.visible
        onActivated: reader.triggerWebAction(WebEngineView.Copy)
    }
    Shortcut { sequences: ["Ctrl++", "Ctrl+="]; onActivated: win.zoom(10) }
    Shortcut { sequence: "Ctrl+-"; onActivated: win.zoom(-10) }
    Shortcut { sequence: "Ctrl+0"; onActivated: backend.zoom = 100 }
    Shortcut { sequence: "F11"; onActivated: win.fullscreen() }
    Shortcut { sequence: "Z"; enabled: win.visibility !== Window.FullScreen; onActivated: win.toggleZen() }
    Shortcut {
        sequence: "Escape"
        enabled: win.reading || win.drawer || findBar.highlighting || chapterPanel.visible
        onActivated: {
            if (findBar.highlighting) findBar.clearMatches()
            else if (win.drawer) win.toggleTree()
            else if (chapterPanel.visible) backend.chaptersOpen = false
            else win.showNormal()
        }
    }
    Shortcut { sequence: "Ctrl+Shift+V"; enabled: backend.isHtml; onActivated: backend.sourceMode = !backend.sourceMode }
    Shortcut { sequence: "Ctrl+R"; onActivated: backend.reload() }
    Shortcut { sequences: ["?", "F1"]; onActivated: help.open() }
    Shortcut { sequences: ["Ctrl+Q", "Q"]; onActivated: win.close() }
    // A focused button takes Space itself.
    Shortcut { sequence: "Space"; enabled: !tree.activeFocus && !(win.activeFocusItem instanceof AbstractButton); onActivated: win.jump(.82) }
    Shortcut { sequences: ["PgDown", "Right"]; enabled: !tree.activeFocus; onActivated: win.jump(.82) }
    Shortcut { sequences: ["Shift+Space", "PgUp", "Left"]; enabled: !tree.activeFocus; onActivated: win.jump(-.82) }
    Shortcut { sequence: "Ctrl+D"; enabled: !tree.activeFocus; onActivated: win.jump(.5) }
    Shortcut { sequence: "Ctrl+U"; enabled: !tree.activeFocus; onActivated: win.jump(-.5) }
    Shortcut { sequences: ["Down", "J"]; enabled: !tree.activeFocus; onActivated: reader.runJavaScript("scrollBy(0, 48)", 1) }
    Shortcut { sequences: ["Up", "K"]; enabled: !tree.activeFocus; onActivated: reader.runJavaScript("scrollBy(0, -48)", 1) }
    Shortcut { sequences: ["Home", "Ctrl+Home", "G, G"]; onActivated: tree.activeFocus ? tree.moveTo(0) : reader.runJavaScript("scrollTo(0, 0)", 1) }
    Shortcut { sequences: ["End", "Ctrl+End", "Shift+G"]; onActivated: tree.activeFocus ? tree.moveTo(tree.rows - 1) : reader.runJavaScript("scrollTo(0, document.documentElement.scrollHeight)", 1) }
    Shortcut { sequence: "J"; enabled: tree.activeFocus; onActivated: tree.moveTo(tree.currentRow + 1) }
    Shortcut { sequence: "K"; enabled: tree.activeFocus; onActivated: tree.moveTo(tree.currentRow - 1) }
    Shortcut { sequence: "H"; enabled: tree.activeFocus; onActivated: tree.goLeft() }
    Shortcut { sequence: "L"; enabled: tree.activeFocus; onActivated: tree.goRight() }

    component PopupBackground: Rectangle {
        color: win.vscode && !win.light ? "#202122" : win.side
        border.color: win.vscode ? (win.light ? "#e4e5e6" : win.line) : Qt.alpha(win.fg, .22)
        radius: theme.radius
    }

    Shortcut { sequence: "Ctrl+F"; onActivated: findBar.start(false) }
    Shortcut { sequence: "/"; onActivated: findBar.start(true) }
    Shortcut { sequences: ["F3", "N"]; onActivated: findBar.step(false) }
    Shortcut { sequences: ["Shift+F3", "Shift+N"]; onActivated: findBar.step(true) }
    Popup {
        id: findBar
        objectName: "findBar"
        modal: true
        dim: false
        focus: true
        width: Math.min(370, win.width - 20)
        x: win.width - width - 10
        y: header.shown ? header.height + 6 : 10
        padding: 8
        background: PopupBackground {}
        property bool vim: false
        property bool highlighting: false
        property int matches: 0
        property int current: 0
        function start(fromSlash) {
            vim = fromSlash
            open()
        }
        function clearMatches() {
            if (highlighting) win.reader.findText("")
            highlighting = false
        }
        function step(backwards) {
            if (!query.text && !visible) return start(false)
            highlighting = query.text !== ""
            win.reader.findText(query.text, backwards ? WebEngineView.FindBackward : 0)
        }
        onOpened: {
            query.forceActiveFocus()
            query.selectAll()
            if (query.text) step(false)
        }
        onClosed: {
            if (!vim) clearMatches()
            win.focusDocument()
        }
        Connections {
            target: win.reader
            function onFindTextFinished(result) {
                page.scheduleViewport()
                findBar.matches = result.numberOfMatches
                findBar.current = result.activeMatch
            }
        }
        contentItem: RowLayout {
            TextField {
                id: query
                Layout.fillWidth: true
                placeholderText: "Find"
                Accessible.name: "Find in document"
                selectByMouse: true
                onTextEdited: findBar.step(false)
                Keys.onPressed: event => {
                    if ([Qt.Key_Return, Qt.Key_Enter, Qt.Key_F3].includes(event.key)) {
                        if (findBar.vim && event.key !== Qt.Key_F3) findBar.close()
                        else findBar.step(!!(event.modifiers & Qt.ShiftModifier))
                        event.accepted = true
                    }
                }
            }
            Label {
                objectName: "findCounter"
                color: win.soft
                visible: query.text.length > 0
                text: findBar.matches ? findBar.current + " / " + findBar.matches : "No matches"
            }
            Tool { enabled: findBar.matches > 0; hint: "Previous match"; path: "M5 15l7-7 7 7"; onClicked: findBar.step(true) }
            Tool { enabled: findBar.matches > 0; hint: "Next match"; path: "M5 9l7 7 7-7"; onClicked: findBar.step(false) }
        }
    }

    component SymbolIcon: Image {
        required property string path
        property color tint: win.soft
        sourceSize: Qt.size(24,24)
        source: !path ? "" : "data:image/svg+xml," + encodeURIComponent('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="' + Qt.rgba(tint.r,tint.g,tint.b,1) + '" stroke-width="1.75" stroke-linecap="round" stroke-linejoin="round"><path d="' + path + '"/></svg>')
        opacity: tint.a
    }
    component ShortcutHint: ToolTip {
        objectName: "shortcutHint"
        visible: parent && parent.visible && (parent.hovered || parent.visualFocus) && !parent.down
        delay: 550
        y: parent ? parent.height + 8 : 0
        Material.foreground: win.fg
        background: PopupBackground {}
        enter: null
        exit: null
    }
    component Tool: AbstractButton {
        id: tool
        required property string hint
        property string path: ""
        property bool selected: false
        implicitWidth: text ? 54 : 34
        implicitHeight: 34
        opacity: enabled ? 1 : .35
        focusPolicy: Qt.TabFocus
        Accessible.name: hint
        hoverEnabled: true
        ShortcutHint { text: tool.hint }
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        background: Rectangle {
            radius: Math.min(5, theme.radius)
            color: tool.hovered || tool.down ? win.hover : "transparent"
            border.width: tool.visualFocus ? 1 : 0
            border.color: win.accent
        }
        contentItem: Item {
            SymbolIcon {
                visible: tool.path !== ""
                anchors.centerIn: parent
                width: 20; height: 20
                path: tool.path
                tint: tool.selected ? win.accent : tool.hovered ? win.fg : win.soft
            }
            Text {
                anchors.centerIn: parent
                font.pixelSize: 13
                color: tool.hovered ? win.fg : win.soft
                text: tool.text
            }
        }
    }

    // The trigger follows the pointer only. Scrolling never changes its geometry.
    Item {
        id: edge
        z: 5
        width: parent.width
        height: header.shown ? header.height : 14
        visible: !win.reading || header.showNumbers
        HoverHandler {
            id: nearTop
            onHoveredChanged: if (hovered) header.revealed = true
        }
        Timer {
            interval: 1800
            running: header.revealed && !nearTop.hovered && !header.held
            onTriggered: header.revealed = false
        }
    }
    Rectangle {
        id: header
        objectName: "header"
        parent: edge // Let the reveal handler observe hover without covering the buttons.
        width: parent.width
        height: bar.height + 17 + (secondRow ? 38 : 0)
        color: win.vscode ? win.side : win.color
        property bool revealed: true
        property bool altHeld: false
        Connections {
            target: backend
            function onAltHeldChanged(held) { header.altHeld = held }
        }
        readonly property bool hasTabs: backend.tabs.length > 1 || (!backend.path && backend.tabs.length > 0)
        readonly property bool showNumbers: altHeld && hasTabs
        readonly property bool secondRow: hasTabs ? win.compact : win.width < 520 && !!win.filename
        readonly property int reservedHeight: !win.reading && !prefs.autoHide ? height : 0
        readonly property int overlayHeight: !win.reading && prefs.autoHide ? height : 0
        readonly property bool held: !prefs.autoHide || options.visible || fonts.visible || help.visible
        readonly property bool shown: showNumbers || (!win.reading && (revealed || held))
        opacity: shown ? 1 : 0
        visible: opacity > 0
        enabled: shown
        Behavior on opacity {
            NumberAnimation { duration: header.shown ? 150 : 320; easing.type: Easing.InOutQuad }
        }
        MouseArea { anchors.fill: parent }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: win.line }
        RowLayout {
            id: bar
            anchors { left: parent.left; right: parent.right; top: parent.top; margins: 8 }
            spacing: 2
            Tool {
                hint: panel.visible ? "Hide file tree  Ctrl+B\nMove edge  Alt+← / →" : "Show file tree  Ctrl+B"
                path: "M5 4h14q2 0 2 2v12q0 2-2 2H5q-2 0-2-2V6q0-2 2-2ZM9 4v16"
                selected: panel.visible
                onClicked: win.toggleTree()
            }
            Tool {
                hint: "Open folder  Ctrl+Shift+O"
                path: "M3 17V6q0-2 2-2h5l2 3h7q2 0 2 2v1M3 18l3-7h16l-3 9H5q-2 0-2-2Z"
                onClicked: backend.pick(true)
            }
            Tool {
                hint: "Open file  Ctrl+O"
                path: "M6 3h8l5 5v13H6ZM14 3v6h5M9 13h7M9 17h5"
                onClicked: backend.pick(false)
            }
            Item {
                id: titleSlot
                Layout.fillWidth: true
            }
            Tool {
                visible: chapterList.count > 0
                hint: chapterPanel.visible ? "Hide chapters  Ctrl+Shift+B\nMove edge  Alt+Shift+← / →" : "Show chapters  Ctrl+Shift+B"
                path: "M3 5h18v14H3ZM15 5v14M6 9h6M6 12h4M6 15h5"
                selected: chapterPanel.visible
                onClicked: win.toggleChapters()
            }
            Tool {
                visible: backend.isHtml
                hint: (backend.sourceMode ? "Show page" : "Show source") + "  Ctrl+Shift+V"
                path: "M7 6l-5 6 5 6M17 6l5 6-5 6M14 4l-4 16"
                selected: backend.sourceMode
                onClicked: backend.sourceMode = !backend.sourceMode
            }
            Tool { enabled: !!win.filename && backend.zoom > 60; hint: "Zoom out  Ctrl+-"; path: "M5 12h14"; onClicked: win.zoom(-10) }
            Tool {
                objectName: "zoomValue"
                enabled: !!win.filename
                hint: "Reset zoom  Ctrl+0"
                text: backend.zoom + "%"
                onClicked: backend.zoom = 100
                WheelHandler {
                    onWheel: event => {
                        if (event.angleDelta.y) win.zoom(event.angleDelta.y > 0 ? 10 : -10)
                        event.accepted = true
                    }
                }
            }
            Tool { enabled: !!win.filename && backend.zoom < 300; hint: "Zoom in  Ctrl++"; path: "M5 12h14M12 5v14"; onClicked: win.zoom(10) }
            Rectangle { Layout.preferredHeight: 18; Layout.preferredWidth: 1; Layout.margins: 5; color: win.line }
            Tool {
                objectName: "settingsButton"
                hint: "Reading settings  Ctrl+,"
                path: "M3 7h3m6 0h9M3 17h9m6 0h3M6 7a3 3 0 1 0 6 0 3 3 0 1 0-6 0M12 17a3 3 0 1 0 6 0 3 3 0 1 0-6 0"
                onClicked: options.open()
            }
            Tool {
                hint: "Full screen  F11"
                path: "M3 9V4h5m8 0h5v5M3 15v5h5m8 0h5v-5"
                onClicked: win.fullscreen()
            }
        }
        Label {
            id: fileTitle
            visible: !header.hasTabs
            text: win.filename || (win.width >= 520 ? "Teleprompter" : "")
            textFormat: Text.PlainText
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideMiddle
            font.pixelSize: 14
            font.weight: Font.Medium
            // Balance the two groups of controls around a single filename.
            leftPadding: win.compact || header.hasTabs ? 0 : bar.width - titleSlot.width - 2 * titleSlot.x
            x: header.secondRow ? 8 : bar.x + titleSlot.x + 6
            y: header.secondRow ? bar.y + bar.height + 4 : bar.y
            width: header.secondRow ? header.width - 16 : Math.max(0, titleSlot.width - 12)
            height: bar.height
        }
        ListView {
            id: strip
            objectName: "tabStrip"
            visible: header.hasTabs
            readonly property real available: fileTitle.width
            readonly property bool overflow: count * (minTabWidth + spacing) - spacing > available
            readonly property int minTabWidth: 150
            x: fileTitle.x + (overflow ? 26 : 0)
            y: fileTitle.y
            width: Math.max(0, available - (overflow ? 52 : 0))
            height: 34
            clip: true
            orientation: ListView.Horizontal
            spacing: 3
            model: backend.tabs
            currentIndex: win.tabIndex
            highlightMoveDuration: 0
            function revealCurrent() {
                if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
            }
            onWidthChanged: Qt.callLater(revealCurrent)
            onCountChanged: Qt.callLater(revealCurrent)
            onCurrentIndexChanged: Qt.callLater(revealCurrent)
            function scrollBy(delta) {
                contentX = Math.max(originX, Math.min(originX + contentWidth - width, contentX + delta))
            }
            WheelHandler {
                enabled: strip.overflow
                onWheel: event => {
                    strip.scrollBy(-(event.angleDelta.y || event.angleDelta.x))
                    event.accepted = true
                }
            }
            delegate: AbstractButton {
                id: tab
                required property string modelData
                required property int index
                objectName: "tab" + index
                readonly property bool active: modelData === backend.path
                width: Math.min(230, Math.max(strip.minTabWidth, (strip.width + strip.spacing) / strip.count - strip.spacing))
                height: strip.height
                focusPolicy: Qt.TabFocus
                Accessible.name: modelData
                Accessible.role: Accessible.PageTab
                Accessible.selected: active
                onClicked: backend.selectTab(index)
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                TapHandler { acceptedButtons: Qt.MiddleButton; onTapped: backend.closeTab(tab.index) }
                background: Rectangle {
                    radius: 4
                    color: tab.active ? (win.vscode ? win.color : Qt.alpha(win.accent, .20))
                                      : tab.hovered ? (win.vscode ? win.color : win.hover) : "transparent"
                    border.width: tab.visualFocus ? 1 : 0
                    border.color: win.accent
                }
                Label {
                    id: number
                    objectName: "tabNumber" + tab.index
                    visible: header.showNumbers && tab.index < tabShortcuts.count
                    anchors { left: parent.left; leftMargin: 7; verticalCenter: parent.verticalCenter }
                    width: 20; height: 20
                    text: tab.index + 1
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    color: win.color
                    background: Rectangle { radius: 4; color: win.fg }
                }
                Label {
                    anchors { left: parent.left; leftMargin: number.visible ? 34 : 10; right: closeButton.left; verticalCenter: parent.verticalCenter }
                    text: tab.modelData.split("/").pop()
                    textFormat: Text.PlainText
                    font.pixelSize: 13
                    font.weight: tab.active ? Font.DemiBold : Font.Normal
                    color: tab.active ? win.fg : win.soft
                    elide: Text.ElideMiddle
                }
                AbstractButton {
                    id: closeButton
                    objectName: "closeTab" + tab.index
                    focusPolicy: Qt.TabFocus
                    anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
                    width: 24; height: 24
                    Accessible.name: "Close " + tab.modelData.split("/").pop()
                    hoverEnabled: true
                    ShortcutHint { text: tab.active ? "Close tab  Ctrl+W" : "Close tab" }
                    onClicked: backend.closeTab(tab.index)
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    background: Rectangle { radius: 4; color: closeButton.hovered || closeButton.visualFocus ? win.hover : "transparent" }
                    contentItem: SymbolIcon { path: "M8 8l8 8M16 8l-8 8"; tint: closeButton.hovered ? win.fg : win.soft }
                }
            }
        }
        Tool {
            id: scrollLeft
            visible: strip.visible && strip.overflow
            enabled: !strip.atXBeginning
            x: strip.x - width; y: strip.y; width: 26
            hint: "Scroll tabs left  Alt+PgUp"
            Shortcut { sequence: "Alt+PgUp"; enabled: scrollLeft.visible && scrollLeft.enabled; onActivated: scrollLeft.click() }
            path: "M15 6l-6 6 6 6"
            onClicked: strip.scrollBy(-strip.minTabWidth)
        }
        Tool {
            id: scrollRight
            visible: strip.visible && strip.overflow
            enabled: !strip.atXEnd
            x: strip.x + strip.width; y: strip.y; width: 26
            hint: "Scroll tabs right  Alt+PgDn"
            Shortcut { sequence: "Alt+PgDown"; enabled: scrollRight.visible && scrollRight.enabled; onActivated: scrollRight.click() }
            path: "M9 6l6 6-6 6"
            onClicked: strip.scrollBy(strip.minTabWidth)
        }
    }
    component Sidebar: Rectangle {
        id: sidebar
        required property bool onRight
        readonly property int savedWidth: onRight ? prefs.chapterWidth : prefs.treeWidth
        readonly property int preferred: Math.max(160, savedWidth || Math.min(310, Math.max(222, win.width * .225)))
        readonly property int maximum: {
            if (onRight ? win.overlayChapters : win.overlayTree)
                return win.width - 48 - (onRight && panel.visible ? panel.width : 0)
            const available = win.width - 320
            if (!panel.visible || !chapterPanel.visible || win.overlayChapters) return available
            // Share the space equally when both requested widths would crowd the reader.
            const other = onRight ? panel : chapterPanel
            return available - Math.min(other.preferred, Math.ceil(available / 2))
        }
        function moveEdge(delta) {
            const next = Math.round(Math.max(160, Math.min(maximum, width + (onRight ? -delta : delta))))
            if (next === width) return
            if (onRight) prefs.chapterWidth = next
            else prefs.treeWidth = next
        }
        anchors { top: parent.top; topMargin: header.reservedHeight; bottom: parent.bottom }
        width: Math.min(preferred, maximum)
        z: 2
        color: win.side
        MouseArea {
            id: grip
            z: 1
            width: 10
            height: parent.height
            // Keep the grab area off the reader's thin scrollbar.
            x: sidebar.onRight ? 0 : sidebar.width - width + 1
            cursorShape: Qt.SizeHorCursor
            hoverEnabled: true
            property real pressX
            onPressed: mouse => pressX = mouse.x
            onPositionChanged: mouse => { if (pressed) sidebar.moveEdge(mouse.x - pressX) }
            Rectangle {
                x: sidebar.onRight ? 0 : parent.width - width - 1
                height: parent.height
                width: grip.containsMouse || grip.pressed ? 3 : 1
                color: width > 1 ? win.accent : win.line
            }
        }
    }
    Sidebar {
        id: panel
        objectName: "panel"
        onRight: false
        visible: win.overlayTree ? win.drawer : prefs.sidebar
        anchors.left: parent.left
        Label {
            id: folder
            objectName: "folder"
            text: backend.folder.split("/").pop() || "/"
            textFormat: Text.PlainText
            font.pixelSize: 14; font.weight: Font.DemiBold
            elide: Text.ElideMiddle
            anchors { left: parent.left; right: parent.right; margins: 19; top: parent.top
                      topMargin: header.overlayHeight + 16 }
        }
        TreeView {
            id: tree
            objectName: "tree"
            anchors { left: parent.left; right: parent.right; top: folder.bottom; bottom: parent.bottom; margins: 9 }
            clip: true
            model: backend.files
            rootIndex: backend.root
            selectionModel: ItemSelectionModel {}
            columnWidthProvider: column => column === 0 ? width : 0
            onWidthChanged: forceLayout()
            ScrollBar.vertical: ScrollBar {}
            function revealFile() {
                if (!visible) return
                const file = backend.fileIndex
                if (!file.valid) return
                // expandToIndex alone can leave a newly opened directory showing only the target.
                for (let dir = file.parent; dir.valid && dir !== rootIndex; dir = dir.parent)
                    if (model.canFetchMore(dir)) model.fetchMore(dir)
                expandToIndex(file)
                forceLayout()
                positionViewAtRow(rowAtIndex(file), TableView.Contain)
            }
            onVisibleChanged: Qt.callLater(revealFile)
            Component.onCompleted: Qt.callLater(revealFile)
            Connections {
                target: backend.files
                // QFileSystemModel sorts after directoryLoaded, moving the file to its final row.
                property bool sortingPath: false
                function onDirectoryLoaded(path) {
                    if (backend.path.startsWith(path + "/")) sortingPath = true
                }
                function onLayoutChanged() {
                    if (sortingPath) Qt.callLater(tree.revealFile)
                    sortingPath = false
                }
            }
            function moveTo(row) {
                if (row < 0 || row >= rows) return
                selectionModel.setCurrentIndex(index(row, 0), ItemSelectionModel.Current)
                positionViewAtRow(row, TableView.Contain)
            }
            function goLeft() {
                if (currentRow < 0) return
                if (isExpanded(currentRow)) collapse(currentRow)
                else if (depth(currentRow)) moveTo(rowAtIndex(index(currentRow, 0).parent))
            }
            function goRight() {
                if (currentRow < 0) return
                if (isExpanded(currentRow)) {
                    if (currentRow + 1 < rows && depth(currentRow + 1) > depth(currentRow)) moveTo(currentRow + 1)
                } else choose(currentRow)
            }
            function choose(row) {
                if (row < 0) return
                const index = tree.index(row, 0)
                if (model.hasChildren(index)) toggleExpanded(row)
                else {
                    backend.open(model.data(index, Qt.UserRole + 1), true)
                }
            }
            Keys.onReturnPressed: choose(currentRow)
            Keys.onEscapePressed: win.focusDocument()
            delegate: Rectangle {
                id: entry
                required property int row
                required property string filePath
                required property string fileName
                required property int depth
                required property bool expanded
                required property bool hasChildren
                readonly property bool active: filePath === backend.path
                readonly property string ext: fileName.split(".").pop().toLowerCase()
                implicitHeight: 34
                implicitWidth: tree.width
                radius: Math.min(4,theme.radius)
                color: {
                    if (win.vscode) {
                        if (active) return win.light ? "#25000000" : "#22ffffff"
                        return mouse.containsMouse ? win.hover : "transparent"
                    }
                    return active ? Qt.alpha(win.accent, mouse.containsMouse ? .34 : .26)
                                  : mouse.containsMouse ? Qt.alpha(win.fg, .14) : "transparent"
                }
                border.color: win.accent
                border.width: tree.activeFocus && tree.currentRow === row ? 1 : 0
                Accessible.name: fileName
                Accessible.role: Accessible.TreeItem
                Accessible.selected: active
                Image {
                    id: icon
                    x: 9 + entry.depth * 17
                    anchors.verticalCenter: parent.verticalCenter
                    width: 19; height: 19
                    sourceSize: Qt.size(38,38)
                    readonly property string name: entry.hasChildren ? (entry.expanded ? "folder-open" : "folder")
                        : ({html:"html", htm:"html", css:"css", md:"markdown", markdown:"markdown", mdx:"markdown", py:"python", cs:"csharp",
                            js:"javascript", mjs:"javascript", cjs:"javascript", jsx:"react", ts:"typescript",
                            mts:"typescript", cts:"typescript", tsx:"react_ts", json:"json", jsonc:"json", txt:"document"})[entry.ext] || "file"
                    source: "qrc:/material/" + name + ".svg"
                }
                Label {
                    anchors { left: icon.right; right: parent.right; margins: 9; verticalCenter: parent.verticalCenter }
                    text: entry.fileName
                    textFormat: Text.PlainText
                    font.pixelSize: 14
                    font.weight: entry.active ? Font.DemiBold : Font.Normal
                    color: entry.active && win.vscode && !win.light ? "#ededed" : win.fg
                    elide: Text.ElideMiddle
                }
                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: tree.choose(entry.row)
                }
            }
        }
    }
    Sidebar {
        id: chapterPanel
        objectName: "chapters"
        onRight: true
        // Reserve the saved width before the reader restores the tab's scroll position.
        visible: backend.chaptersOpen && !win.drawer && (page.chapters === null || chapterList.count > 0)
        anchors.right: parent.right
        Label {
            id: chapterTitle
            text: "Chapters"
            font.pixelSize: 14; font.weight: Font.DemiBold
            anchors { left: parent.left; leftMargin: 19; top: parent.top; topMargin: header.overlayHeight + 16 }
        }
        Tool {
            anchors { right: parent.right; rightMargin: 9; verticalCenter: chapterTitle.verticalCenter }
            hint: "Close chapters  Ctrl+Shift+B"
            path: "M6 6l12 12M6 18L18 6"
            onClicked: backend.chaptersOpen = false
        }
        ListView {
            id: chapterList
            anchors { left: parent.left; right: parent.right; top: chapterTitle.bottom; bottom: parent.bottom; margins: 9 }
            clip: true
            model: page.chapters
            property int activeIndex: -1
            function revealChapter() {
                if (visible && activeIndex >= 0) positionViewAtIndex(activeIndex, ListView.Contain)
            }
            onModelChanged: activeIndex = -1
            onVisibleChanged: {
                if (visible) page.scheduleViewport()
                else activeIndex = -1
            }
            onActiveIndexChanged: Qt.callLater(revealChapter)
            onHeightChanged: Qt.callLater(revealChapter)
            ScrollBar.vertical: ScrollBar {}
            delegate: AbstractButton {
                id: chapter
                required property int index
                required property var modelData
                objectName: "chapter" + index
                width: chapterList.width
                height: 34
                leftPadding: 10 + (modelData.level - 1) * 14
                rightPadding: 10
                focusPolicy: Qt.TabFocus
                readonly property bool active: index === chapterList.activeIndex
                Accessible.name: modelData.title
                Accessible.selected: active
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                background: Rectangle {
                    radius: Math.min(4, theme.radius)
                    color: chapter.active ? Qt.alpha(win.accent, chapter.hovered ? .19 : .12)
                                          : chapter.hovered ? win.hover : "transparent"
                    border.width: chapter.visualFocus ? 1 : 0
                    border.color: win.accent
                }
                contentItem: Label {
                    text: chapter.modelData.title
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: 14
                    font.weight: chapter.modelData.level === 1 ? Font.DemiBold : Font.Normal
                }
                onClicked: {
                    page.runJavaScript("jumpToChapter(" + index + ")")
                    page.scheduleViewport()
                    if (win.overlayChapters) backend.chaptersOpen = false
                    win.focusDocument()
                }
            }
        }
    }
    Item {
        id: surface
        focus: true
        anchors { left: parent.left; leftMargin: panel.visible && !win.overlayTree ? panel.width : 0
                  right: parent.right; rightMargin: chapterPanel.visible && !win.overlayChapters ? chapterPanel.width : 0
                  top: parent.top; topMargin: header.reservedHeight; bottom: parent.bottom }
        WebEngineView {
            id: page
            objectName: "page"
            anchors.fill: parent
            visible: backend.path !== "" && !backend.error && (backend.html !== "" || backend.busy)
            backgroundColor: win.color
            url: "qrc:/reader.html"
            settings.navigateOnDropEnabled: false
            settings.localContentCanAccessFileUrls: false
            settings.javascriptCanAccessClipboard: true
            settings.localContentCanAccessRemoteUrls: false
            settings.focusOnNavigationEnabled: false
            onContextMenuRequested: request => request.accepted = true
            function linkAt(x, y, callback) {
                if (!visible || !ready || backend.busy) return
                const file = backend.path
                runJavaScript("document.elementFromPoint(" + x + "," + y + ")?.closest('a[href]')?.href || ''", 1, url => {
                    if (file === backend.path) callback(/^https?:\/\//i.test(url) ? url : "")
                })
            }
            onLinkHovered: url => linkHint.text = url.toString()
            onScrollPositionChanged: {
                linkHint.text = ""
                scheduleViewport()
                saveDelay.restart()
            }
            property int closeCount: 0
            function savePositions(andClose = false) {
                if (!ready) return
                const before = closeCount
                runJavaScript("snapshot()", saved => {
                    // A closed path may already belong to a new tab.
                    if (before !== closeCount) return savePositions(andClose)
                    if (saved) backend.savePositions(saved)
                    if (andClose) win.close()
                })
            }
            property bool ready: false
            property var styleData: {
                const palette = {}
                for (const key of Object.keys(win.ink)) palette[key] = String(win.ink[key])
                return [palette, win.light, win.vscode, 14 * backend.zoom / 100,
                    fonts.code ? prefs.textFont : fonts.preview, fonts.code ? fonts.preview : prefs.codeFont,
                    header.overlayHeight]
            }
            property int revision: 0
            property bool lazy: false
            property var chapters: null
            property bool displayed: false
            function scheduleViewport() {
                if (ready && (lazy || chapterList.visible) && !viewport.running) viewport.start()
            }
            Timer {
                id: viewport
                interval: 16
                onTriggered: {
                    const version = page.revision
                    if (chapterList.visible && chapterList.count) {
                        page.runJavaScript("currentChapter()", index => {
                            if (page.revision === version && chapterList.visible) chapterList.activeIndex = index
                        })
                    }
                    if (!page.lazy) return
                    page.runJavaScript("visibleCode(" + version + ")", request => {
                        if (request && page.revision === version) backend.highlight(request)
                    })
                }
            }
            onWidthChanged: scheduleViewport()
            onHeightChanged: scheduleViewport()
            Timer {
                id: deferredFormat
                interval: 250
                onTriggered: page.refresh()
            }
            function refresh() {
                deferredFormat.stop()
                if (!ready || backend.busy || backend.error || !backend.html) {
                    ++revision
                    displayed = lazy = false
                    chapters = backend.busy || !ready ? null : []
                    return
                }
                // A formatting pass must not replace an active match or selection.
                if (!displayed) return showPreview()
                if (findBar.highlighting) return deferredFormat.start()
                const version = revision
                runJavaScript("getSelection().isCollapsed", clear => {
                    if (page.revision !== version || !page.displayed) return
                    if (!clear || findBar.highlighting) deferredFormat.start()
                    else page.showPreview()
                })
            }
            function showPreview() {
                const version = ++revision
                const args = [backend.path, backend.html, styleData, version]
                displayed = true
                lazy = false
                runJavaScript("render(..." + JSON.stringify(args) + ")", result => {
                    if (page.revision !== version || !result) return
                    page.lazy = result.lazy
                    page.chapters = result.chapters
                    page.scheduleViewport()
                })
            }
            // A theme switch updates the palette, mode and fonts in the same event.
            onStyleDataChanged: if (ready) Qt.callLater(restyle)
            function restyle() {
                runJavaScript("stylePage(..." + JSON.stringify([backend.path, styleData]) + ")")
                scheduleViewport()
            }
            onLoadingChanged: info => {
                if (info.status === WebEngineView.LoadSucceededStatus) {
                    runJavaScript("loadPositions(" + JSON.stringify(backend.positions()) + ")")
                    ready = true
                    refresh()
                }
            }
            Connections {
                target: backend
                function onContentChanged() { page.refresh() }
                function onColorsReady(response) {
                    if (page.ready && page.lazy) page.runJavaScript("paintCode(..." + response + ")")
                }
                function onTabClosed(path) {
                    ++page.closeCount
                    if (page.ready) page.runJavaScript("forgetPosition(" + JSON.stringify(path) + ")")
                }
                function onPathChanged() {
                    Qt.callLater(tree.revealFile)
                    page.chapters = null
                    page.displayed = page.lazy = false
                    ++page.revision
                    findBar.clearMatches()
                    saveDelay.restart()
                    linkHint.text = ""
                    if (!backend.path) win.revealTree()
                    else win.focusDocument()
                }
                function onPickerFailed() { pickerError.open() }
            }
        }
        Label {
            id: linkHint
            objectName: "linkHint"
            visible: page.visible && text !== ""
            anchors { left: parent.left; bottom: parent.bottom; margins: 10 }
            width: Math.min(implicitWidth, parent.width - 20)
            padding: 6
            textFormat: Text.PlainText
            font.pixelSize: 13
            color: win.fg
            wrapMode: Text.WrapAnywhere
            maximumLineCount: 3
            elide: Text.ElideRight
            background: Rectangle { radius: 4; color: win.side; border.color: win.line }
        }
        Loader {
            id: preview
            anchors.fill: parent
            anchors.topMargin: header.overlayHeight
            active: backend.pageUrl.toString() !== ""
            sourceComponent: WebEngineView {
                objectName: "htmlPage"
                property string loadedPath: ""
                onLoadingChanged: info => {
                    loadedPath = ""
                    if (info.status === WebEngineView.LoadSucceededStatus && info.url === backend.pageUrl) {
                        loadedPath = backend.path
                        runJavaScript("scrollTo(0," + backend.htmlScroll(loadedPath) + ")", 1)
                    }
                }
                onScrollPositionChanged: {
                    if (!loadedPath) return
                    backend.setHtmlScroll(loadedPath, scrollPosition.y / zoomFactor)
                    saveDelay.restart()
                }
                url: backend.pageUrl
                zoomFactor: backend.zoom / 100
                settings.javascriptEnabled: false
                settings.localContentCanAccessRemoteUrls: false
                settings.unknownUrlSchemePolicy: WebEngineSettings.DisallowUnknownUrlSchemes
                settings.navigateOnDropEnabled: false
                settings.focusOnNavigationEnabled: false
                onContextMenuRequested: request => request.accepted = true
                onNavigationRequested: request => {
                    if (!request.isMainFrame || request.url.toString() !== backend.pageUrl.toString())
                        request.reject()
                }
            }
        }
        // Intercept Ctrl+wheel before WebEngine can apply its own zoom.
        MouseArea {
            anchors.fill: parent
            cursorShape: undefined // Its default arrow would hide the page's own cursors.
            acceptedButtons: Qt.LeftButton
            onPressed: mouse => {
                mouse.accepted = page.visible && !!(mouse.modifiers & (Qt.ControlModifier | Qt.MetaModifier))
            }
            onClicked: mouse => page.linkAt(mouse.x, mouse.y, url => { if (url) Qt.openUrlExternally(url) })
            onWheel: wheel => {
                const delta = wheel.angleDelta.y || wheel.pixelDelta.y
                wheel.accepted = !!(wheel.modifiers & Qt.ControlModifier) && delta !== 0
                if (wheel.accepted) win.zoom(delta > 0 ? 10 : -10)
            }
        }
        Rectangle {
            visible: (win.drawer && win.overlayTree) || (chapterPanel.visible && win.overlayChapters)
            anchors.fill: parent; color: "#44000000"
            MouseArea {
                anchors.fill: parent
                onClicked: {
                    if (win.drawer) win.drawer = false
                    else backend.chaptersOpen = false
                }
            }
        }
        Rectangle {
            anchors.fill: parent
            visible: backend.busy && !backend.html
            color: win.color
        }
        ColumnLayout {
            anchors.centerIn: parent
            width: parent.width * .8
            spacing: 12
            visible: (!page.visible && !preview.active) || (backend.busy && !backend.html)
            Label {
                Layout.fillWidth: true
                text: backend.error || (backend.busy ? "Preparing preview…"
                    : backend.path ? "This file is empty."
                    : panel.visible ? "Choose a file in the file tree or drop it here."
                                    : "Drop a file or folder here.")
                color: win.fg
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
            Button {
                Layout.alignment: Qt.AlignHCenter
                visible: !backend.busy
                objectName: "openFile"
                text: "Open file"
                flat: true
                highlighted: true
                onClicked: backend.pick(false)
                HoverHandler { cursorShape: Qt.PointingHandCursor }
            }
        }
    }
    DropArea {
        anchors.fill: parent
        z: 3
        onDropped: drop => { if (drop.hasUrls) backend.openUrls(drop.urls) }
    }
    component Setting: MenuItem {
        property string key: ""
        implicitHeight: 36
        font.pixelSize: 14
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        Label {
            anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
            text: parent.key
            color: win.soft
        }
    }
    component ThemeSetting: Setting {
        property int mode: 0
        property string slug: ""
        checkable: true
        autoExclusive: true
        checked: prefs.mode === mode && win.pinnedTheme === slug
        hoverEnabled: true
        readonly property bool previewing: visible && highlighted && (hovered || visualFocus)
        onPreviewingChanged: {
            if (previewing) win.themePreview = this
            else if (win.themePreview === this) win.themePreview = null
        }
        onTriggered: {
            prefs.omarchyTheme = slug
            prefs.mode = mode
        }
    }
    Menu {
        id: options
        objectName: "options"
        x: win.width - width - 10
        y: header.height
        width: Math.min(304, win.width - 20)
        verticalPadding: 4
        background: PopupBackground {}
        onAboutToShow: theme.reload()
        delegate: Setting { objectName: "themeMenu" }
        Setting { objectName: "fontsButton"; text: "Fonts…"; onTriggered: fonts.open() }
        Setting {
            text: "Auto-hide toolbar"
            key: "Z"
            checkable: true
            checked: prefs.autoHide
            onTriggered: win.toggleZen()
        }
        Setting {
            objectName: "formatButton"
            text: "Format preview"
            checkable: true
            checked: prefs.formatPreview
            onTriggered: { prefs.formatPreview = !prefs.formatPreview; backend.formatted = prefs.formatPreview }
        }
        Setting { text: "Keyboard shortcuts"; key: "F1"; onTriggered: help.open() }
        MenuSeparator {}
        Repeater {
            model: ["Omarchy · Auto", "VS Code · Dark 2026", "VS Code · Light 2026"]
            ThemeSetting {
                required property int index
                required property string modelData
                text: modelData
                objectName: "mode" + index
                mode: index
            }
        }
        Menu {
            title: win.pinnedTheme ? "Omarchy · " + win.themeName(win.pinnedTheme) : "Omarchy themes"
            enabled: theme.installed.length > 0
            width: Math.min(260, win.width - 20)
            height: Math.min(implicitHeight, win.height - 20)
            verticalPadding: 4
            background: PopupBackground {}
            Repeater {
                model: theme.installed
                ThemeSetting {
                    required property string modelData
                    objectName: "theme-" + modelData
                    text: win.themeName(modelData)
                    slug: modelData
                }
            }
        }
    }
    FontPicker {
        id: fonts
        objectName: "fonts"
        width: Math.min(320, win.width - 20)
        height: Math.min(460, win.compact ? Math.max(240, win.height * .6) : win.height - 70)
        x: win.width - width - 10
        y: win.compact ? win.height - height - 10 : header.height
        background: PopupBackground {}
        textFont: prefs.textFont
        codeFont: prefs.codeFont
        onChosen: (forCode, family) => {
            if (forCode) prefs.codeFont = family
            else prefs.textFont = family
        }
    }
    Dialog {
        id: help
        objectName: "help"
        modal: true; focus: true
        dim: false
        anchors.centerIn: parent
        width: Math.min(560, win.width - 20)
        padding: 18
        topPadding: 8
        title: "Keyboard shortcuts"
        background: PopupBackground {}
        header: Label {
            text: help.title
            padding: help.padding
            bottomPadding: 6
            font.pixelSize: 18
            font.weight: Font.DemiBold
            Tool {
                anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter; verticalCenterOffset: 6 }
                path: "M6 6l12 12M18 6L6 18"
                hint: "Close  Esc"
                onClicked: help.close()
            }
        }
        contentItem: ScrollView {
            id: shortcuts
            focus: true
            implicitHeight: Math.min(keys.implicitHeight, win.height - 100)
            contentWidth: availableWidth
            ScrollBar.vertical.policy: keys.implicitHeight > height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            Column {
                id: keys
                width: shortcuts.availableWidth - shortcuts.effectiveScrollBarWidth - 6
                spacing: 18
                Repeater {
                    model: [
                        [["Open file", "Ctrl+O"], ["Open folder", "Ctrl+Shift+O"],
                         ["Toggle file tree", "Ctrl+B"], ["Switch focus", "F6"],
                         ["Toggle chapters", "Ctrl+Shift+B"], ["Copy selection", "Ctrl+C · ⌘C"],
                         ["Move file tree edge", "Alt+← / →"], ["Move chapter edge", "Alt+Shift+← / →"],
                         ["Focus file tree", "Ctrl+H · Ctrl+Shift+E"], ["Focus document", "Ctrl+L"],
                         ["Navigate tree", "← ↓ ↑ → · h j k l"]],
                        [["Show tab numbers", "Hold Alt"], ["Select tab", "Alt+1 … 9"],
                         ["Next tab", "Ctrl+Tab · Ctrl+PgDn · L · ]b"],
                         ["Previous tab", "Ctrl+Shift+Tab · Ctrl+PgUp · H · [b"], ["Close tab", "Ctrl+W"],
                         ["Scroll tabs", "Alt+PgUp / PgDn"]],
                        [["Scroll", "↓ / ↑ · j / k"], ["Half page", "Ctrl+D / Ctrl+U"],
                         ["Next page", "Space · PgDn · →"], ["Previous page", "Shift+Space · PgUp · ←"],
                         ["Start / end", "Home / End · gg / G"], ["Find in document", "Ctrl+F · /"],
                         ["Next match", "F3 · n"], ["Previous match", "Shift+F3 · N"]],
                        [["Zoom in / out", "Ctrl++ / Ctrl+−"], ["Reset zoom", "Ctrl+0"],
                         ["Reading settings", "Ctrl+,"], ["Auto-hide toolbar", "Z"], ["Full screen", "F11 / Esc"],
                         ["HTML page / source", "Ctrl+Shift+V"], ["Reload", "Ctrl+R"], ["Quit", "Q · Ctrl+Q"]]
                    ]
                    Column {
                        required property var modelData
                        width: keys.width
                        spacing: 7
                        Repeater {
                            model: parent.modelData
                            Row {
                                required property var modelData
                                width: keys.width
                                spacing: 12
                                Label {
                                    width: parent.width * .44
                                    text: parent.modelData[0]
                                    wrapMode: Text.Wrap
                                }
                                Label {
                                    width: parent.width * .56 - parent.spacing
                                    text: parent.modelData[1]
                                    color: win.soft
                                    wrapMode: Text.Wrap
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    Dialog {
        id: pickerError
        objectName: "pickerError"
        anchors.centerIn: parent
        width: Math.min(380, win.width - 24)
        background: PopupBackground {}
        contentItem: Label { text: "Couldn’t open the selection. Drag a local file or folder into the window."; wrapMode: Text.Wrap }
        standardButtons: Dialog.Ok
        HoverHandler { parent: pickerError.standardButton(Dialog.Ok); cursorShape: Qt.PointingHandCursor }
    }
}
