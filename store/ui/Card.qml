import QtQuick
import qs.Common

// Small floating surface kept inside its parent, placed under (or above) a spot.
Rectangle {
    property rect spot
    readonly property bool above: spot.y + spot.height + 6 + height > parent.height && spot.y - 6 - height >= 0

    x: Math.max(0, Math.min(parent.width - width, spot.x))
    y: Math.max(0, above ? spot.y - 6 - height : Math.min(parent.height - height, spot.y + spot.height + 6))
    z: 50
    radius: Theme.cornerRadius
    color: Theme.surfaceContainerHigh
    border.width: 1
    border.color: Theme.outlineStrong

    // Clicks must not fall through to the note.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
        z: -1
        onWheel: wheel => wheel.accepted = true
    }
}
