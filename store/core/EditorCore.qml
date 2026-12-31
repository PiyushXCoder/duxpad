// The rich text surface: a TextEdit driven by DocumentController. No DMS imports, so it can be tested alone.
import QtQuick
import "../native"

TextEdit {
    id: edit

    property alias controller: ctl
    property var look: ({})
    property color accent: "#6699ff"
    property color quoteColor: accent
    property color codeSurface: "#22808080"
    property color lineColor: "#66808080"
    property real boxRadius: 12
    property real barWidth: 4
    property real barRadius: 2
    property real ruleWidth: 1
    property real frameWidth: 2
    property real gripSize: 16
    property string folder: ""
    property string assetsFolder: ""
    property int selectedImage: -1
    readonly property bool dragging: grip.active
    property rect visibleArea: Qt.rect(0, 0, width, height)

    signal edited
    signal linkRequested        // Ctrl+K
    signal linkOpened(string href)
    signal escapePressed
    signal findRequested
    signal menuRequested(real x, real y)
    // Lets an open popup (the slash menu) take keys first; it sets event.accepted.
    signal keyOffered(var event)

    textFormat: TextEdit.RichText
    wrapMode: TextEdit.Wrap
    selectByMouse: true
    persistentSelection: true
    baseUrl: folder ? "file://" + folder.split("/").map(encodeURIComponent).join("/") + "/" : ""

    function load(text, plain) {
        selectedImage = -1;
        ctl.load(text, plain);
    }
    function save() {
        return ctl.save();
    }
    function refreshOverlays() {
        overlayTimer.restart();
    }

    DocumentController {
        id: ctl
        textDocument: edit.textDocument
        cursorPosition: edit.cursorPosition
        selectionStart: edit.selectionStart
        selectionEnd: edit.selectionEnd
        look: edit.look
        folder: edit.folder
        assetsFolder: edit.assetsFolder
        onCursorRequested: position => {
            edit.deselect();
            edit.cursorPosition = Math.min(position, edit.length);
        }
        onSelectionRequested: (start, end) => {
            if (start === end) {
                edit.deselect();
                edit.cursorPosition = end;
            } else {
                edit.select(start, end);
            }
        }
        onEdited: {
            edit.selectedImage = -1;
            edit.edited();
            edit.refreshOverlays();
        }
        onLoaded: edit.refreshOverlays()
    }

    onContentSizeChanged: refreshOverlays()
    onVisibleAreaChanged: refreshOverlays()
    onLinkActivated: href => {}

    Keys.priority: Keys.BeforeItem
    Keys.onShortcutOverride: event => {
        // Keep Ctrl+Z and friends for the controller.
        if (event.modifiers & Qt.ControlModifier)
            event.accepted = event.key === Qt.Key_Z || event.key === Qt.Key_Y;
    }
    Keys.onPressed: event => {
        edit.keyOffered(event);
        if (event.accepted)
            return;
        if (event.key === Qt.Key_Escape) {
            event.accepted = true;
            if (edit.selectedImage >= 0)
                edit.selectedImage = -1;
            else
                edit.escapePressed();
            return;
        }
        if (event.modifiers & Qt.ControlModifier) {
            if (event.key === Qt.Key_K && !ctl.plain) {
                event.accepted = true;
                edit.linkRequested();
                return;
            }
            if (event.key === Qt.Key_F) {
                event.accepted = true;
                edit.findRequested();
                return;
            }
        }
        if ((event.key === Qt.Key_Backspace || event.key === Qt.Key_Delete) && edit.selectedImage >= 0) {
            const at = edit.selectedImage;
            edit.selectedImage = -1;
            edit.remove(at, at + 1);
            event.accepted = true;
            return;
        }
        event.accepted = ctl.handleKey(event.key, event.modifiers);
    }

    TapHandler {
        acceptedButtons: Qt.LeftButton
        acceptedModifiers: Qt.ControlModifier
        onTapped: point => {
            const href = edit.linkAt(point.position.x, point.position.y);
            if (href)
                edit.linkOpened(href);
        }
    }
    TapHandler {
        acceptedButtons: Qt.LeftButton
        acceptedModifiers: Qt.NoModifier
        gesturePolicy: TapHandler.DragThreshold
        onTapped: point => {
            const image = ctl.imageAt(point.position.x, point.position.y);
            edit.selectedImage = image.position ?? -1;
        }
    }
    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: point => edit.menuRequested(point.position.x, point.position.y)
    }
    HoverHandler {
        id: hover
        cursorShape: edit.hoveredLink || ctl.checkboxAt(point.position.x, point.position.y) >= 0 ? Qt.PointingHandCursor : Qt.IBeamCursor
    }

    Timer {
        id: overlayTimer
        interval: 0
        onTriggered: {
            decor.model = ctl.decorations(edit.visibleArea.y - 200, edit.visibleArea.y + edit.visibleArea.height + 200);
            frame.info = edit.selectedImage >= 0 ? ctl.imageInfo(edit.selectedImage) : ({});
        }
    }
    onSelectedImageChanged: refreshOverlays()

    // Quote bars, code boxes and dividers, drawn behind the text.
    Repeater {
        id: decor
        delegate: Rectangle {
            required property var modelData
            readonly property string kind: modelData.type
            z: -1
            x: modelData.x + (kind === "quote" ? edit.barWidth : 0)
            y: kind === "divider" ? modelData.y + modelData.height / 2 : modelData.y
            width: kind === "quote" ? edit.barWidth : Math.max(0, edit.width - modelData.x)
            height: kind === "divider" ? edit.ruleWidth : modelData.height
            radius: kind === "quote" ? edit.barRadius : kind === "code" ? edit.boxRadius : 0
            color: kind === "quote" ? edit.quoteColor : kind === "code" ? edit.codeSurface : edit.lineColor
        }
    }

    // Selected image: outline and a corner grip to resize it.
    Rectangle {
        id: frame
        property var info: ({})
        property real liveWidth: 0
        readonly property real ratio: info.width > 0 ? info.height / info.width : 1
        visible: edit.selectedImage >= 0 && info.width > 0
        x: info.x ?? 0
        y: info.y ?? 0
        width: grip.active ? liveWidth : (info.width ?? 0)
        height: width * ratio
        color: grip.active ? Qt.alpha(edit.accent, 0.15) : "transparent"
        border.color: edit.accent
        border.width: edit.frameWidth

        Rectangle {
            objectName: "imageGrip"
            width: edit.gripSize
            height: width
            radius: width / 2
            color: edit.accent
            anchors.horizontalCenter: parent.right
            anchors.verticalCenter: parent.bottom
            HoverHandler {
                cursorShape: Qt.SizeFDiagCursor
            }
            DragHandler {
                id: grip
                target: null
                dragThreshold: 2
                margin: 8
                grabPermissions: PointerHandler.CanTakeOverFromAnything
                property real from: 0
                onActiveChanged: {
                    const at = edit.selectedImage;
                    if (active) {
                        from = frame.info.width;
                        frame.liveWidth = from;
                    } else if (at >= 0) {
                        ctl.setImageWidth(at, Math.round(frame.liveWidth));
                        edit.selectedImage = at;
                    }
                }
                onActiveTranslationChanged: {
                    if (active)
                        frame.liveWidth = Math.max(32, Math.min(edit.width - frame.x, from + activeTranslation.x));
                }
            }
        }
    }
}
