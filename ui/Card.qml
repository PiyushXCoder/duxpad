import QtQuick
import qs.Common

// Small floating surface kept inside its parent, placed under (or above) a spot.
Rectangle {
    property rect spot
    readonly property real gap: Theme.spacingXS
    readonly property bool above: spot.y + spot.height + gap + height > parent.height && spot.y - gap - height >= 0

    x: Math.max(0, Math.min(parent.width - width, spot.x))
    y: Math.max(0, above ? spot.y - gap - height : Math.min(parent.height - height, spot.y + spot.height + gap))
    z: 50
    radius: Theme.cornerRadius
    color: Theme.surfaceContainerHigh
    border.width: Theme.outlineWidth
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
