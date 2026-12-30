import QtQuick
import qs.Common
import qs.DCommon.Widgets
import qs.Modules.Plugins

PluginSettings {
    pluginId: "duxpad"

    StringSetting {
        settingKey: "fontFamily"
        label: "Font"
        description: "Font for notes. Leave empty to use the shell font."
        placeholder: "Shell font"
        defaultValue: ""
    }
    SliderSetting {
        settingKey: "fontSize"
        label: "Text size"
        defaultValue: 15
        minimum: 10
        maximum: 28
        unit: "px"
    }
    ToggleSetting {
        settingKey: "autosave"
        label: "Save files automatically"
        description: "Applies to files opened from elsewhere. When off, press Ctrl+S to save them. Your own notes are always saved."
        defaultValue: true
    }
    StyledText {
        width: parent.width
        wrapMode: Text.WordWrap
        text: "The panel's side, gap and transparency follow the built-in notepad's settings."
        font.pixelSize: Theme.fontSizeSmall
        color: Theme.surfaceVariantText
    }
}
