import QtQuick
import qs.Common
import qs.DCommon.Widgets

Row {
    id: bar

    required property var controller
    property var hits: []
    property int at: -1
    signal closed
    signal shown(int start, int end)

    function open(text) {
        visible = true;
        if (text && !text.includes("\u2029"))
            field.text = text;
        search(true);
        field.forceActiveFocus();
        field.selectAll();
    }
    function close() {
        if (!visible)
            return;
        visible = false;
        controller.query = "";
        closed();
    }
    function search(jump) {
        controller.query = field.text;
        hits = controller.find(field.text);
        const from = controller.selectionStart;
        at = hits.length ? Math.max(0, hits.findIndex(h => h >= from)) : -1;
        if (jump && at >= 0)
            shown(hits[at], hits[at] + field.text.length);
    }
    function step(by) {
        if (!hits.length)
            return;
        at = (at + by + hits.length) % hits.length;
        shown(hits[at], hits[at] + field.text.length);
    }

    visible: false
    spacing: Theme.spacingXS

    DTextField {
        id: field
        width: parent.width - count.width - 3 * closeButton.width - 4 * parent.spacing
        placeholderText: "Find"
        leftIconName: "search"
        leftIconSize: Theme.iconSizeMedium
        keyForwardTargets: [keys]
        onTextEdited: bar.search(true)
        Item {
            id: keys
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Escape)
                    bar.close();
                else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_F3)
                    bar.step(event.modifiers & Qt.ShiftModifier ? -1 : 1);
                else
                    return;
                event.accepted = true;
            }
        }
    }
    StyledText {
        id: count
        width: Theme.fontSizeSmall * 5
        horizontalAlignment: Text.AlignHCenter
        anchors.verticalCenter: parent.verticalCenter
        text: field.text === "" ? "" : bar.hits.length ? (bar.at + 1) + "/" + bar.hits.length : "None"
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.surfaceVariantText
    }
    ToolButton { anchors.verticalCenter: parent.verticalCenter; iconName: "keyboard_arrow_up"; tooltipText: "Previous (Shift+Enter)"; onClicked: bar.step(-1) }
    ToolButton { anchors.verticalCenter: parent.verticalCenter; iconName: "keyboard_arrow_down"; tooltipText: "Next (Enter)"; onClicked: bar.step(1) }
    ToolButton { id: closeButton; anchors.verticalCenter: parent.verticalCenter; iconName: "close"; tooltipText: "Close (Esc)"; onClicked: bar.close() }
}
