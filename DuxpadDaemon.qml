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

    NoteStore {
        id: notes
        autosave: root.pluginData.autosave ?? true
        onFailed: message => ToastService.showError("Duxpad", message)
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
            slideoutWidth: 480
            expandable: true
            expandedWidthValue: 960
            edgeGap: SettingsData.notepadEffectiveEdgeGap
            frameSurfaceEnabled: true
            slideEdge: SettingsData.notepadSlideoutSide
            customTransparency: Theme.notepadTransparency
            contentSource: Qt.resolvedUrl("ui/Panel.qml")
            contentProperties: ({
                    slideout: slideout,
                    store: notes,
                    plugin: root
                })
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
