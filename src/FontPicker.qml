import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Popup {
    id: picker
    required property string textFont
    required property string codeFont
    readonly property bool code: tabs.currentIndex === 1
    readonly property string saved: code ? codeFont : textFont
    readonly property var families: visible ? Array.from(Qt.fontFamilies()) : []
    readonly property var choices: search.text.trim()
        ? families.filter(name => name.toLowerCase().includes(search.text.trim().toLowerCase()))
        : [""].concat(families)
    readonly property string preview: visible && list.currentIndex >= 0 ? choices[list.currentIndex] ?? saved : saved
    signal chosen(bool forCode, string family)

    modal: true
    dim: false
    focus: true
    padding: 10
    onOpened: resetList()
    onClosed: search.clear()
    function resetList() {
        search.clear()
        search.forceActiveFocus()
        list.currentIndex = -1
        list.positionViewAtIndex(Math.max(0, choices.indexOf(saved)), ListView.Center)
    }
    function choose(index) {
        if (index < 0 || index >= choices.length) return
        chosen(code, choices[index])
        close()
    }
    contentItem: ColumnLayout {
        spacing: 8
        TabBar {
            id: tabs
            Layout.fillWidth: true
            onCurrentIndexChanged: if (picker.opened) picker.resetList()
            TabButton { text: "Text"; HoverHandler { cursorShape: Qt.PointingHandCursor } }
            TabButton { text: "Code"; objectName: "codeTab"; HoverHandler { cursorShape: Qt.PointingHandCursor } }
        }
        TextField {
            id: search
            objectName: "fontSearch"
            Layout.fillWidth: true
            placeholderText: "Search fonts"
            Accessible.name: placeholderText
            selectByMouse: true
            onTextChanged: {
                list.currentIndex = -1
                list.positionViewAtBeginning()
            }
            Keys.onDownPressed: list.incrementCurrentIndex()
            Keys.onUpPressed: list.decrementCurrentIndex()
            onAccepted: picker.choose(list.currentIndex < 0 && text.trim() ? 0 : list.currentIndex)
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            currentIndex: -1
            model: picker.choices
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: row
                required property int index
                required property string modelData
                objectName: "fontRow" + index
                width: list.width
                height: 36
                text: modelData || "Default"
                highlighted: ListView.isCurrentItem || modelData === picker.saved
                hoverEnabled: true
                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                    onPointChanged: if (picker.opened && hovered) list.currentIndex = row.index
                    onHoveredChanged: {
                        if (picker.opened && hovered) list.currentIndex = row.index
                        else if (list.currentIndex === row.index) list.currentIndex = -1
                    }
                }
                onClicked: picker.choose(index)
                contentItem: RowLayout {
                    Label {
                        Layout.fillWidth: true
                        text: row.text
                        textFormat: Text.PlainText
                        font.bold: row.modelData === picker.saved
                        elide: Text.ElideRight
                    }
                    Label {
                        visible: row.modelData !== ""
                        text: "Aa 01"
                        font.family: row.modelData
                        font.pixelSize: 16
                    }
                }
            }
            Label { anchors.centerIn: parent; visible: !list.count; text: "No matching fonts" }
        }
    }
}
