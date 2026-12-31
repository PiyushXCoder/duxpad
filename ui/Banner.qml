import QtQuick
import qs.Common
import qs.DCommon.Widgets

Rectangle {
    id: banner
    property string message: ""
    property string primary: ""
    property string secondary: ""
    signal primaryChosen
    signal secondaryChosen

    visible: message !== ""
    height: visible ? body.height + Theme.spacingM * 2 : 0
    radius: Theme.cornerRadius
    color: Theme.warningHover
    border.width: Theme.outlineWidth
    border.color: Theme.warning

    Column {
        id: body
        x: Theme.spacingM
        y: Theme.spacingM
        width: parent.width - 2 * x
        spacing: Theme.spacingS
        StyledText {
            width: parent.width
            wrapMode: Text.WordWrap
            text: banner.message
            textFormat: Text.PlainText
            color: Theme.surfaceText
            font.pixelSize: Theme.fontSizeSmall
        }
        Row {
            spacing: Theme.spacingS
            DButton { visible: banner.primary !== ""; text: banner.primary; buttonHeight: Theme.buttonHeightXS; onClicked: banner.primaryChosen() }
            DButton { visible: banner.secondary !== ""; text: banner.secondary; variant: "tonal"; buttonHeight: Theme.buttonHeightXS; onClicked: banner.secondaryChosen() }
        }
    }
}
