import QtQuick
import qs.Common
import qs.DCommon.Widgets

// Shows a link's address with open / edit / remove, or two fields to edit it.
Card {
    id: card

    property var link: null // { start, end, href, text }
    property bool editing: false
    readonly property bool hovered: hover.hovered
    signal openRequested(string href)
    signal applied(int start, int end, string href, string text)
    signal removed(int position)
    signal closed

    function show(at, l) {
        spot = at;
        link = l;
        editing = false;
    }
    function edit(at, l) {
        spot = at;
        link = l;
        textField.text = l.text;
        hrefField.text = l.href;
        editing = true;
        const first = l.text === "" ? textField : hrefField;
        Qt.callLater(() => {
            first.forceActiveFocus();
            first.selectAll();
        });
    }
    function hide() {
        const was = editing;
        link = null;
        editing = false;
        if (was)
            closed();
    }
    function apply() {
        if (!link || hrefField.text.trim() === "")
            return;
        const l = link;
        applied(l.start, l.end, hrefField.text.trim(), textField.text || hrefField.text.trim());
        hide();
    }

    visible: link !== null
    width: Math.min(parent.width, 340)
    height: body.height + Theme.spacingS * 2

    HoverHandler { id: hover }

    Column {
        id: body
        x: Theme.spacingS
        y: Theme.spacingS
        width: parent.width - 2 * x
        spacing: Theme.spacingS

        Row {
            visible: !card.editing
            width: parent.width
            StyledText {
                width: parent.width - openButton.width * 3
                anchors.verticalCenter: parent.verticalCenter
                text: card.link?.href ?? ""
                textFormat: Text.PlainText
                color: Theme.primary
                font.pixelSize: Theme.fontSizeSmall
                elide: Text.ElideMiddle
                maximumLineCount: 1
                wrapMode: Text.NoWrap
            }
            ToolButton { id: openButton; iconName: "open_in_new"; tooltipText: "Open (Ctrl+click)"; onClicked: { card.openRequested(card.link.href); card.hide(); } }
            ToolButton { iconName: "edit"; tooltipText: "Edit"; onClicked: card.edit(card.spot, card.link) }
            ToolButton { iconName: "link_off"; tooltipText: "Remove link"; onClicked: { const at = card.link.start + 1; card.hide(); card.removed(at); } }
        }
        DTextField {
            id: textField
            visible: card.editing
            width: parent.width
            placeholderText: "Text"
            keyForwardTargets: [keys]
            keyNavigationTab: hrefField
            onAccepted: card.apply()
        }
        DTextField {
            id: hrefField
            visible: card.editing
            width: parent.width
            placeholderText: "https://"
            keyForwardTargets: [keys]
            keyNavigationBacktab: textField
            onAccepted: card.apply()
        }
        Row {
            visible: card.editing
            anchors.right: parent.right
            spacing: Theme.spacingS
            DButton { text: "Cancel"; variant: "text"; buttonHeight: Theme.buttonHeightXS; onClicked: card.hide() }
            DButton { text: "Save"; buttonHeight: Theme.buttonHeightXS; enabled: hrefField.text.trim() !== ""; onClicked: card.apply() }
        }
        Item {
            id: keys
            Keys.onEscapePressed: event => {
                card.hide();
                event.accepted = true;
            }
        }
    }
}
