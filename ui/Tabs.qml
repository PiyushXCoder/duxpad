import QtQuick
import qs.Common
import qs.DCommon.Widgets

Row {
    id: tabs

    required property var store
    property int editing: -1
    property int dragFrom: -1
    property int dragTo: -1
    signal switched(int index)
    signal closed(int index)
    signal added
    signal done // focus should go back to the editor

    height: Theme.buttonHeightXS
    spacing: Theme.spacingXS

    readonly property real tabWidth: Math.max(110, Math.min(240, (scroller.width - (store.tabs.length - 1) * spacing) / Math.max(1, store.tabs.length)))
    readonly property real step: tabWidth + spacing

    function showCurrent() {
        const left = store.current * step;
        if (left < scroller.contentX)
            scroller.contentX = left;
        else if (left + tabWidth > scroller.contentX + scroller.width)
            scroller.contentX = left + tabWidth - scroller.width;
    }
    Connections {
        target: tabs.store
        function onCurrentChanged() { Qt.callLater(tabs.showCurrent); }
        function onTabsChanged() { Qt.callLater(tabs.showCurrent); }
    }

    DFlickable {
        id: scroller
        width: parent.width - addButton.width - parent.spacing
        height: parent.height
        clip: true
        horizontal: true
        showScrollBar: false
        interactive: tabs.dragFrom < 0
        contentWidth: tabs.store.tabs.length * tabs.step - tabs.spacing
        contentHeight: height

        Repeater {
            // Rows are matched by index so that typing a title does not rebuild the tab being renamed.
            model: tabs.store.tabs.length
            delegate: Rectangle {
                id: tab
                required property int index
                readonly property var note: tabs.store.tabs[index] ?? ({})
                readonly property bool active: tabs.store.current === index
                readonly property bool dragged: tabs.dragFrom === index
                readonly property bool renaming: tabs.editing === index
                property real offset: 0
                // Neighbours step aside to show where the dragged tab will land.
                readonly property int shift: tabs.dragFrom < 0 || dragged ? 0 : index > tabs.dragFrom && index <= tabs.dragTo ? -1 : index < tabs.dragFrom && index >= tabs.dragTo ? 1 : 0

                x: index * tabs.step + (dragged ? offset : shift * tabs.step)
                z: dragged ? 1 : 0
                width: tabs.tabWidth
                height: scroller.height
                radius: Theme.cornerRadius
                color: active ? Theme.selectedContainer : area.containsMouse ? Theme.primaryHoverLight : dragged ? Theme.surfaceContainerHigh : "transparent"
                border.width: active ? 0 : Theme.outlineWidth
                border.color: dragged ? Theme.primary : Theme.outlineMedium

                MouseArea {
                    id: area
                    anchors.fill: parent
                    enabled: !tab.renaming
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.MiddleButton
                    cursorShape: tab.dragged ? Qt.ClosedHandCursor : Qt.PointingHandCursor
                    preventStealing: true
                    property real startX: 0
                    onPressed: mouse => startX = mapToItem(scroller.contentItem, mouse.x, 0).x
                    onPositionChanged: mouse => {
                        if (!pressed || tabs.store.tabs.length < 2)
                            return;
                        const moved = mapToItem(scroller.contentItem, mouse.x, 0).x - startX;
                        if (tabs.dragFrom < 0 && Math.abs(moved) > 10)
                            tabs.dragFrom = tabs.dragTo = tab.index;
                        if (!tab.dragged)
                            return;
                        tab.offset = moved;
                        tabs.dragTo = Math.max(0, Math.min(tabs.store.tabs.length - 1, tab.index + Math.round(moved / tabs.step)));
                    }
                    function drop(commit) {
                        const from = tabs.dragFrom, to = tabs.dragTo;
                        tabs.dragFrom = tabs.dragTo = -1;
                        tab.offset = 0;
                        if (commit && from >= 0)
                            tabs.store.move(from, to);
                        return from >= 0;
                    }
                    onCanceled: drop(false)
                    onReleased: mouse => {
                        if (drop(true))
                            tabs.done();
                        else if (mouse.button === Qt.MiddleButton)
                            tabs.closed(tab.index);
                        else
                            tabs.switched(tab.index);
                    }
                    onDoubleClicked: tabs.editing = tab.index
                }

                StyledText {
                    visible: !tab.renaming
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.spacingM
                    anchors.right: closeButton.left
                    anchors.verticalCenter: parent.verticalCenter
                    text: tab.note.title ?? ""
                    textFormat: Text.PlainText
                    font.pixelSize: Theme.fontSizeSmall
                    font.weight: Theme.fontWeightMedium
                    color: tab.active ? Theme.onSelectedContainer : Theme.surfaceText
                    elide: Text.ElideRight
                    wrapMode: Text.NoWrap
                    maximumLineCount: 1
                }
                ToolButton {
                    id: closeButton
                    visible: !tab.renaming
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.spacingXXS
                    anchors.verticalCenter: parent.verticalCenter
                    buttonSize: Theme.iconSize
                    iconSize: Theme.iconSizeSmall
                    circular: true
                    iconName: "close"
                    onClicked: tabs.closed(tab.index)
                }
                Loader {
                    anchors.fill: parent
                    active: tab.renaming
                    sourceComponent: DTextField {
                        id: field
                        property bool finished: false
                        function finish(save) {
                            if (finished)
                                return;
                            finished = true;
                            if (save)
                                tabs.store.rename(tab.index, text);
                            tabs.editing = -1;
                            tabs.done();
                        }
                        text: tab.note.title
                        font.pixelSize: Theme.fontSizeSmall
                        topPadding: 0
                        bottomPadding: 0
                        keyForwardTargets: [escapeKey]
                        onEditingFinished: finish(true)
                        Item {
                            id: escapeKey
                            Keys.onEscapePressed: event => {
                                field.finish(false);
                                event.accepted = true;
                            }
                        }
                        Timer {
                            running: true
                            interval: 20
                            onTriggered: {
                                field.forceActiveFocus();
                                field.selectAll();
                            }
                        }
                    }
                }
            }
        }
    }
    ToolButton {
        id: addButton
        anchors.verticalCenter: parent.verticalCenter
        iconName: "add"
        tooltipText: "New note (Ctrl+T)"
        onClicked: tabs.added()
    }
}
