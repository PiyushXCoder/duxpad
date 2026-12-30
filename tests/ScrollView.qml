import QtQuick
import "core"

// The editor in a scrolling viewport, as the panel shows it.
Flickable {
    id: flick
    property alias editor: ed
    contentWidth: width
    contentHeight: ed.height
    clip: true
    EditorCore {
        id: ed
        width: flick.width
        height: Math.max(implicitHeight, flick.height)
        visibleArea: Qt.rect(0, flick.contentY, flick.width, flick.height)
        onCursorRectangleChanged: {
            if (cursorRectangle.y < flick.contentY)
                flick.contentY = cursorRectangle.y;
            else if (cursorRectangle.y + cursorRectangle.height > flick.contentY + flick.height)
                flick.contentY = cursorRectangle.y + cursorRectangle.height - flick.height;
        }
    }
}
