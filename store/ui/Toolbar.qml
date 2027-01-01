import QtQuick
import qs.Common
import qs.DCommon.Widgets

Flow {
    id: bar

    required property var controller
    readonly property var s: controller.state
    property bool full: true // false leaves out the formatting and insert buttons
    signal acted
    signal linkRequested
    signal imageRequested
    signal tableRequested(Item from)
    signal colorRequested(Item from)
    signal findRequested
    signal moreRequested(Item from)

    spacing: Theme.spacingXXS

    function run(action) {
        action();
        acted();
    }

    component Format: ToolButton {
        required property string name
        visible: bar.full
        on: !!bar.s[name]
        enabled: !bar.controller.plain
        onClicked: bar.run(() => bar.controller.toggleFormat(name))
    }
    component Kind: ToolButton {
        required property string kind
        visible: bar.full
        enabled: !bar.controller.plain
        onClicked: bar.run(() => bar.controller.setBlock(on ? "text" : kind))
    }

    Kind { kind: "h1"; iconName: "format_h1"; tooltipText: "Heading 1 (Ctrl+1)"; on: bar.s.heading === 1 }
    Kind { kind: "h2"; iconName: "format_h2"; tooltipText: "Heading 2 (Ctrl+2)"; on: bar.s.heading === 2 }
    Kind { kind: "h3"; iconName: "format_h3"; tooltipText: "Heading 3 (Ctrl+3)"; on: bar.s.heading === 3 }
    Format { name: "bold"; iconName: "format_bold"; tooltipText: "Bold (Ctrl+B)" }
    Format { name: "italic"; iconName: "format_italic"; tooltipText: "Italic (Ctrl+I)" }
    Format { name: "underline"; iconName: "format_underlined"; tooltipText: "Underline (Ctrl+U)" }
    Format { name: "strike"; iconName: "strikethrough_s"; tooltipText: "Strikethrough (Ctrl+Shift+S)" }
    Format { name: "mark"; iconName: "ink_highlighter"; tooltipText: "Highlight (Ctrl+Shift+H)" }
    ToolButton {
        id: colorButton
        visible: bar.full
        iconName: "format_color_text"
        tooltipText: "Text color (Ctrl+Shift+C)"
        enabled: !bar.controller.plain
        iconColor: bar.s.color ? bar.s.color : Theme.surfaceText
        onClicked: bar.colorRequested(colorButton)
    }
    Format { name: "code"; iconName: "code"; tooltipText: "Code (Ctrl+E)" }
    Kind { kind: "bullet"; iconName: "format_list_bulleted"; tooltipText: "Bulleted list (Ctrl+Shift+8)"; on: bar.s.list === "bullet" }
    Kind { kind: "number"; iconName: "format_list_numbered"; tooltipText: "Numbered list (Ctrl+Shift+7)"; on: bar.s.list === "number" }
    Kind { kind: "check"; iconName: "checklist"; tooltipText: "Checklist (Ctrl+Shift+9)"; on: bar.s.list === "check" }
    Kind { kind: "quote"; iconName: "format_quote"; tooltipText: "Quote"; on: !!bar.s.quote }
    Kind { kind: "code"; iconName: "code_blocks"; tooltipText: "Code block"; on: !!bar.s.codeBlock }
    ToolButton { visible: bar.full; iconName: "horizontal_rule"; tooltipText: "Divider"; enabled: !bar.controller.plain; onClicked: bar.run(() => bar.controller.insertDivider()) }
    ToolButton { visible: bar.full; iconName: "link"; tooltipText: "Link (Ctrl+K)"; enabled: !bar.controller.plain; on: !!bar.s.link; onClicked: bar.linkRequested() }
    ToolButton { visible: bar.full; iconName: "image"; tooltipText: "Image"; enabled: !bar.controller.plain; onClicked: bar.imageRequested() }
    ToolButton { visible: bar.full; id: tableButton; iconName: "table"; tooltipText: "Table"; enabled: !bar.controller.plain; on: !!bar.s.table; onClicked: bar.tableRequested(tableButton) }
    ToolButton { iconName: "undo"; tooltipText: "Undo (Ctrl+Z)"; enabled: !!bar.s.canUndo; onClicked: bar.run(() => bar.controller.undo()) }
    ToolButton { iconName: "redo"; tooltipText: "Redo (Ctrl+Shift+Z)"; enabled: !!bar.s.canRedo; onClicked: bar.run(() => bar.controller.redo()) }
    ToolButton { iconName: "search"; tooltipText: "Find (Ctrl+F)"; onClicked: bar.findRequested() }
    ToolButton { id: moreButton; iconName: "more_vert"; tooltipText: "More"; onClicked: bar.moreRequested(moreButton) }
}
