import QtQuick
import qs.Common
import qs.DCommon.Widgets

// Opens while "/word" is being typed. Keys arrive through the editor, which keeps focus.
Card {
    id: menu

    property string query: ""     // includes the slash; empty when closed
    property string dismissed: "" // query prefix the user closed with Escape
    property int index: 0
    signal chosen(string action)

    readonly property var all: [
        { action: "text", name: "Text", icon: "notes", words: "paragraph plain" },
        { action: "h1", name: "Heading 1", icon: "format_h1", words: "h1 title" },
        { action: "h2", name: "Heading 2", icon: "format_h2", words: "h2" },
        { action: "h3", name: "Heading 3", icon: "format_h3", words: "h3" },
        { action: "check", name: "Checklist", icon: "checklist", words: "todo task checkbox" },
        { action: "bullet", name: "Bulleted list", icon: "format_list_bulleted", words: "unordered points" },
        { action: "number", name: "Numbered list", icon: "format_list_numbered", words: "ordered" },
        { action: "table", name: "Table", icon: "table", words: "grid" },
        { action: "image", name: "Image", icon: "image", words: "picture photo" },
        { action: "link", name: "Link", icon: "link", words: "url" },
        { action: "quote", name: "Quote", icon: "format_quote", words: "blockquote" },
        { action: "code", name: "Code block", icon: "code_blocks", words: "snippet" },
        { action: "divider", name: "Divider", icon: "horizontal_rule", words: "line rule hr" }
    ]
    readonly property var matches: {
        const q = query.slice(1).trim().toLowerCase();
        return all.filter(e => (e.name.toLowerCase() + " " + e.words).split(" ").some(w => w.startsWith(q)) || e.name.toLowerCase().startsWith(q));
    }
    readonly property bool open: query !== "" && matches.length > 0 && !(dismissed && query.startsWith(dismissed))

    onQueryChanged: {
        index = 0;
        if (query === "")
            dismissed = "";
    }
    onIndexChanged: list.revealIndex(index)

    function handleKey(event) {
        if (!open)
            return;
        switch (event.key) {
        case Qt.Key_Down: index = (index + 1) % matches.length; break;
        case Qt.Key_Up: index = (index + matches.length - 1) % matches.length; break;
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Tab: chosen(matches[index].action); break;
        case Qt.Key_Escape: dismissed = query; break;
        default: return;
        }
        event.accepted = true;
    }

    readonly property real rowHeight: Theme.buttonHeightXS

    visible: open
    width: 220
    height: Math.min(list.contentHeight, rowHeight * 8) + Theme.spacingXS * 2

    DListView {
        id: list
        anchors.fill: parent
        anchors.margins: Theme.spacingXS
        clip: true
        model: menu.matches
        delegate: Rectangle {
            required property int index
            required property var modelData
            width: list.width
            height: menu.rowHeight
            radius: Theme.cornerRadius
            color: index === menu.index ? Theme.selectedContainer : "transparent"
            Row {
                anchors.verticalCenter: parent.verticalCenter
                x: Theme.spacingS
                spacing: Theme.spacingS
                DIcon { name: modelData.icon; size: Theme.iconSizeMedium; color: index === menu.index ? Theme.onSelectedContainer : Theme.surfaceText; anchors.verticalCenter: parent.verticalCenter }
                StyledText { text: modelData.name; font.pixelSize: Theme.fontSizeMedium; color: index === menu.index ? Theme.onSelectedContainer : Theme.surfaceText; anchors.verticalCenter: parent.verticalCenter }
            }
            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                onPositionChanged: menu.index = index
                onClicked: menu.chosen(modelData.action)
            }
        }
    }
}
