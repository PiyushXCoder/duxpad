// Shows two panels on one store, off-screen, and runs drive.qml against them. See run.sh.
import QtQuick
import QtQuick.Window
import Quickshell
import qs.Common
import "duxpad/core"
import "duxpad/ui"

Scope {
    id: root
    NoteStore { id: notes; property string lastError: ""; onFailed: m => lastError = m }
    QtObject { id: options; property var pluginData: ({}) }
    component Slide: QtObject { property bool isVisible: true; property bool suppressOverlayLayer; property bool hoverDismissSuspended; signal revealed; function hide() { isVisible = false; } }
    Slide { id: one }
    Slide { id: two }
    Window {
        visible: true
        width: 480; height: 900
        Item {
            id: page
            anchors.fill: parent
            Rectangle { anchors.fill: parent; color: Theme.surface }
            Panel { id: panel; anchors.fill: parent; anchors.margins: 16; slideout: one; store: notes; plugin: options }
            Drive { panel: panel; other: otherPanel; notes: notes; page: page; slide: one; options: options; out: Quickshell.env("SHOT_DIR") }
        }
    }
    Window { visible: true; width: 480; height: 600; Panel { id: otherPanel; anchors.fill: parent; slideout: two; store: notes; plugin: options } }
}
