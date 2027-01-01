import QtQuick
import Quickshell
import Quickshell.Io
import Quickshell.Wayland
import qs.Common
import qs.Services
import qs.Widgets
import qs.Modules.Plugins
import "core"

PluginComponent {
    id: root

    property var popoutService: null

    // A number from the settings page, or the fallback while it isn't set.
    function number(key, fallback) {
        const n = Number(pluginData[key] ?? NaN);
        return isNaN(n) ? fallback : n;
    }

    NoteStore {
        id: notes
        autosave: root.pluginData.autosave ?? true
        onFailed: message => ToastService.showError("Duxpad", message)
    }

    DriveBackup {
        store: notes
        onTrouble: message => ToastService.showWarning("Duxpad", message)
        onNotice: message => ToastService.showInfo("Duxpad", message)
    }

    Variants {
        id: slideouts
        model: SettingsData.getFilteredScreens("notepad")

        delegate: DSlideout {
            id: slideout
            title: "Duxpad"
            // Stay focusable while our own file browser is up (Panel sets suppressOverlayLayer): it takes the
            // keyboard exclusively, and the compositor only hands it back to a surface that still wants it.
            WlrLayershell.keyboardFocus: !isVisible || (ModalManager.currentModalsByScreen[modelData?.name ?? ""] && !suppressOverlayLayer) ? WlrKeyboardFocus.None : CompositorService.isMango ? WlrKeyboardFocus.Exclusive : WlrKeyboardFocus.OnDemand
            layerNamespace: "dms:duxpad"
            readonly property real roomiest: Math.max(320, (modelData?.width ?? 1920) - edgeGap * 2)
            slideoutWidth: Math.min(roomiest, root.number("width", 480))
            expandable: true
            expandedWidth: root.pluginData.startExpanded ?? false
            expandedWidthValue: Math.min(roomiest, Math.max(slideoutWidth, root.number("expandedWidth", 960)))
            // DSlideout makes the window exactly as wide as the expanded panel, but the panel also sits a gap away
            // from the edge and overshoots while it springs open. Without the extra room its far corners are cut off.
            implicitWidth: expandedWidthValue + edgeGap + 64
            edgeGap: root.pluginData.customGap ? root.number("gap", 4) : SettingsData.notepadEffectiveEdgeGap
            frameSurfaceEnabled: true
            slideEdge: ["left", "right"].includes(root.pluginData.side) ? root.pluginData.side : SettingsData.notepadSlideoutSide
            customTransparency: root.pluginData.customOpacity ? root.number("opacity", 100) / 100 : Theme.notepadTransparency
            contentSource: Qt.resolvedUrl("ui/Panel.qml")
            contentProperties: ({
                    slideout: slideout,
                    store: notes,
                    plugin: root
                })
        }
    }

    // Makes the panel once the shell has settled, so that even the first opening has nothing to wait for.
    // Other screens make theirs when first opened.
    Timer {
        running: true
        interval: 4000
        onTriggered: {
            const p = root.panel();
            if (p)
                p.contentRequested = true;
        }
    }

    // The panel on the focused screen, else one that is open, else the first.
    function panel() {
        const all = slideouts.instances, name = CompositorService.getFocusedScreenName();
        return all.find(s => name && s.modelData?.name === name) ?? all.find(s => s.isVisible) ?? all[0] ?? null;
    }
    function withPanel(action) {
        const p = panel();
        if (!p)
            return "DUXPAD_NO_SCREEN";
        action(p);
        return "DUXPAD_OK";
    }

    IpcHandler {
        target: "duxpad"

        function toggle(): string {
            return root.withPanel(p => p.toggle());
        }
        function open(): string {
            return root.withPanel(p => p.show());
        }
        function close(): string {
            return root.withPanel(p => p.hide());
        }
        function expand(): string {
            return root.withPanel(p => { p.expandedWidth = true; if (!p.isVisible) p.show(); });
        }
        function collapse(): string {
            return root.withPanel(p => { p.expandedWidth = false; if (!p.isVisible) p.show(); });
        }
        function toggleExpand(): string {
            return root.withPanel(p => p.expandedWidth = !p.expandedWidth);
        }
        function newNote(): string {
            return root.withPanel(p => { notes.init(); notes.newNote(); p.show(); });
        }
        function openFile(path: string): string {
            if (!path)
                return open();
            notes.init();
            if (!notes.openFile(path))
                return "DUXPAD_FILE_NOT_FOUND";
            return root.withPanel(p => p.show());
        }
    }

    Component.onDestruction: {
        for (const s of slideouts.instances)
            s.loadedItem?.commit();
        notes.flush();
        notes.keepUnsaved();
    }
}
