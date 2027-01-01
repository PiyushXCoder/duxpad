import QtQuick
import qs.Common
import qs.Modules.Plugins
import qs.Modules.Settings.Widgets

PluginSettings {
    id: root
    pluginId: "duxpad"

    property var saved: ({})
    function refresh() {
        const all = {};
        for (const key of ["fontFamily", "monoFontFamily", "fontSize", "side", "width", "expandedWidth", "startExpanded", "customOpacity", "opacity", "customGap", "gap", "formatButtons", "autosave"])
            all[key] = loadValue(key, undefined);
        saved = all;
    }
    // Turning on a custom value starts from what is on screen now.
    function customize(flag, on, key, current) {
        if (on && saved[key] === undefined)
            saveValue(key, current);
        saveValue(flag, on);
    }
    onPluginServiceChanged: refresh()

    Connections {
        target: root.pluginService
        function onPluginDataChanged(id) {
            if (id === root.pluginId)
                root.refresh();
        }
    }

    SettingsCard {
        title: "Text"

        SettingsFontDropdownRow {
            text: "Font"
            description: "Default is the shell font"
            defaultFamily: Theme.fontFamily
            currentFont: root.saved.fontFamily ?? ""
            onFontSelected: family => root.saveValue("fontFamily", family)
        }
        SettingsFontDropdownRow {
            text: "Code font"
            description: "Default is the shell's monospace font"
            defaultFamily: Theme.monoFontFamily
            currentFont: root.saved.monoFontFamily ?? ""
            onFontSelected: family => root.saveValue("monoFontFamily", family)
        }
        SettingsSliderRow {
            text: "Text size"
            description: "Headings scale with it"
            minimum: 10
            maximum: 28
            unit: "px"
            value: root.saved.fontSize ?? 15
            onSliderValueChanged: value => root.saveValue("fontSize", value)
        }
    }

    SettingsCard {
        title: "Panel"

        SettingsButtonGroupRow {
            text: "Side"
            description: "Auto follows the built-in notepad"
            model: ["Auto", "Left", "Right"]
            values: ["", "left", "right"]
            value: root.saved.side ?? ""
            fallbackValue: ""
            onValueSelected: value => root.saveValue("side", value)
        }
        SettingsSliderRow {
            text: "Width"
            minimum: 360
            maximum: 960
            step: 10
            unit: "px"
            value: root.saved.width ?? 480
            onSliderValueChanged: value => root.saveValue("width", value)
        }
        SettingsSliderRow {
            text: "Expanded width"
            description: "Never narrower than the width above, or wider than the screen"
            minimum: 600
            maximum: 1920
            step: 20
            unit: "px"
            value: root.saved.expandedWidth ?? 960
            onSliderValueChanged: value => root.saveValue("expandedWidth", value)
        }
        SettingsToggleRow {
            text: "Start expanded"
            checked: root.saved.startExpanded ?? false
            onToggled: on => root.saveValue("startExpanded", on)
        }
        SettingsToggleSliderRow {
            text: "Custom opacity"
            description: "When off, follows the built-in notepad"
            sliderText: "Opacity"
            minimum: 0
            maximum: 100
            unit: "%"
            checked: root.saved.customOpacity ?? false
            value: root.saved.opacity ?? Math.round(Theme.notepadTransparency * 100)
            onToggled: on => root.customize("customOpacity", on, "opacity", value)
            onSliderValueChanged: value => root.saveValue("opacity", value)
        }
        SettingsToggleSliderRow {
            text: "Custom gap"
            description: "Space between the panel and the screen edges. When off, follows the built-in notepad"
            sliderText: "Gap"
            minimum: 0
            maximum: 64
            unit: "px"
            checked: root.saved.customGap ?? false
            value: root.saved.gap ?? SettingsData.notepadEffectiveEdgeGap
            onToggled: on => root.customize("customGap", on, "gap", value)
            onSliderValueChanged: value => root.saveValue("gap", value)
        }
        SettingsToggleRow {
            text: "Formatting buttons"
            description: "When off, only undo, redo, find and More are shown. Shortcuts and the / menu still work"
            checked: root.saved.formatButtons ?? true
            onToggled: on => root.saveValue("formatButtons", on)
        }
    }

    SettingsCard {
        title: "Files"

        SettingsToggleRow {
            text: "Save files automatically"
            description: "Applies to files opened from elsewhere. When off, press Ctrl+S to save them. Your own notes are always saved"
            checked: root.saved.autosave ?? true
            onToggled: on => root.saveValue("autosave", on)
        }
    }

    // Loaded apart, so that the settings above still open if the native part is missing or out of date.
    Loader {
        width: parent?.width ?? 0
        source: "ui/DriveCard.qml"
    }
}
