import QtQuick
import qs.Common
import qs.DCommon.Widgets

// Toolbar button that never takes focus from the editor.
DActionButton {
    property bool on: false
    focusPolicy: Qt.NoFocus
    buttonSize: Theme.buttonHeightXXS
    iconSize: Theme.iconSizeMedium
    circular: false
    iconColor: !enabled ? Theme.withAlpha(Theme.surfaceText, 0.35) : on ? Theme.onSelectedContainer : Theme.surfaceText
    backgroundColor: on ? Theme.selectedContainer : "transparent"
}
