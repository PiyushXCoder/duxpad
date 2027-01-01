import QtQuick
import Quickshell
import qs.Common
import qs.Services
import qs.DCommon.Widgets
import qs.Modals.FileBrowser
import "../core"

// Contents of the slide panel: tabs, toolbar and the editor for the current note.
FocusScope {
    id: panel

    property var slideout: null
    property var store: null
    property var plugin: null

    property var shownId: null    // the note in the editor
    property bool stale: false    // changed elsewhere while this panel was hidden
    property string problem: ""   // why the current note can't be shown: "", "missing", "binary", "unreadable", "large"
    property bool dirty: false
    readonly property alias editor: edit
    readonly property bool shown: slideout?.isVisible ?? true
    readonly property var options: plugin?.pluginData ?? ({})
    readonly property var imageTypes: ["png", "jpg", "jpeg", "gif", "webp", "bmp"]

    readonly property bool conflicted: shownId !== null && store.conflict?.id === shownId
    // Re-read whenever the text or the caret changes.
    readonly property string slashText: { void edit.length; void edit.cursorPosition; return edit.activeFocus ? edit.controller.slashQuery() : ""; }

    focus: true

    // A part that is made the first time it is needed, then kept. Most are never opened, and together they
    // would take longer to make, and more memory, than the rest of the panel.
    component Later: QtObject {
        required property Component source
        required property Item home
        property var item: null
        function get() {
            return item ?? (item = source.createObject(home));
        }
    }
    onConflictedChanged: if (conflicted) conflictBanner.get()
    onProblemChanged: if (problem) problemBanner.get()
    onSlashTextChanged: if (slashText) slash.get()

    // ---- moving text between the editor and the store

    function commit() {
        commitTimer.stop();
        longestWait.stop();
        if (shownId === null || problem)
            return;
        store.remember(shownId, edit.cursorPosition, Math.round(flick.contentY));
        if (!dirty)
            return;
        dirty = false;
        store.update(shownId, edit.save(), panel, edit.controller.title());
    }
    function show(allowLarge) {
        const tab = store.currentTab;
        if (!tab)
            return;
        if (shownId !== tab.id) {
            commit();
            closeCards();
            find.item?.close();
        }
        stale = false;
        const again = shownId === tab.id;
        const cursor = again ? edit.cursorPosition : tab.cursor, scroll = again ? flick.contentY : tab.scroll;
        const r = store.open(tab.id, allowLarge);
        shownId = tab.id;
        problem = r.ok ? "" : r.error;
        if (edit.folder !== store.folderFor(tab))
            edit.load("", true); // the old note's images don't exist in the new folder
        edit.folder = store.folderFor(tab);
        edit.assetsFolder = store.assetsFor(tab);
        edit.load(r.ok ? r.text : "", tab.plain);
        dirty = false;
        edit.cursorPosition = Math.min(cursor, edit.length);
        flick.contentY = Math.max(0, Math.min(scroll, flick.contentHeight - flick.height));
        focusEditor();
    }
    function focusEditor() {
        if (tabs.editing < 0)
            edit.forceActiveFocus();
    }
    function closeCards() {
        linkCard.item?.hide();
        if (colors.item)
            colors.item.visible = false;
        if (sizes.item)
            sizes.item.visible = false;
    }

    Component.onCompleted: {
        store.init();
        show();
        if (store.lastClosed)
            closedNotice.get();
        if (!shown)
            trimTimer.start(); // made ahead of time
    }
    onShownChanged: {
        if (!shown) {
            commit();
            closeCards();
            store.flush();
            trimTimer.restart();
        } else {
            trimTimer.stop();
            if (stale)
                show();
            Qt.callLater(focusEditor);
        }
    }
    Connections {
        target: panel.store
        function onCurrentTabChanged() {
            if (panel.store.ready && panel.store.currentTab?.id !== panel.shownId)
                panel.show();
        }
        function onLastClosedChanged() {
            if (panel.store.lastClosed)
                closedNotice.get();
        }
        function onCollect() {
            panel.commit();
        }
        function onTextReplaced(id, source) {
            if (id !== panel.shownId || source === panel)
                return;
            if (panel.shown)
                panel.show();
            else
                panel.stale = true;
        }
    }
    Connections {
        target: panel.slideout
        ignoreUnknownSignals: true
        function onRevealed() {
            panel.focusEditor();
        }
    }
    Timer {
        id: trimTimer // once the slide-out is over
        interval: 3000
        onTriggered: panel.store.files.giveBackMemory()
    }
    Timer {
        id: longestWait // nonstop typing must not put off saving forever
        interval: 1800
        onTriggered: panel.commit()
    }
    Timer {
        id: commitTimer
        interval: 250
        onTriggered: {
            panel.commit();
            if (find.item?.visible)
                find.item.search(false);
        }
    }

    // ---- actions

    function openLink(href) {
        const url = store.files.linkTarget(href, edit.folder);
        if (url)
            Qt.openUrlExternally(url);
        else
            ToastService.showError("Duxpad", "This link was not opened. Only web, mail and existing file links are, and never programs.");
    }
    function editLink() {
        const at = edit.positionToRectangle(edit.selectionStart), c = edit.controller;
        const link = edit.selectionStart === edit.selectionEnd ? c.linkAt(edit.cursorPosition) : ({});
        const spot = flick.mapFromItem(edit, at.x, at.y, 1, at.height);
        if (colors.item)
            colors.item.visible = false;
        if (sizes.item)
            sizes.item.visible = false;
        linkCard.get().edit(Qt.rect(spot.x, spot.y, 1, spot.height), link.href ? link : {
            start: edit.selectionStart,
            end: edit.selectionEnd,
            href: "",
            text: edit.selectedText.replace(/[\u2028\u2029]/g, " ")
        });
    }
    function insert(action) {
        const c = edit.controller;
        c.removeSlash();
        switch (action) {
        case "table": c.insertTable(3, 3); break;
        case "image": pickImage(); return;
        case "link": editLink(); return;
        case "divider": c.insertDivider(); break;
        default: c.setBlock(action);
        }
        focusEditor();
    }
    function addFiles(paths) {
        for (const p of paths) {
            const path = decodeURIComponent(p.toString().replace(/^file:\/\//, "")); // drops give encoded addresses
            if (imageTypes.includes(path.split(".").pop().toLowerCase()) && !edit.controller.plain && !problem)
                edit.controller.insertImageFile(path);
            else
                store.openFile(path);
        }
        focusEditor();
    }
    function browse(kind) {
        commit();
        browser.kind = kind;
        browser.active = true;
        browser.item.open();
    }
    function pickImage() {
        browse("image");
    }
    function saveNow() {
        commit();
        store.flush(shownId);
    }
    function toggleCard(popup, from) {
        const was = popup.visible, p = card.mapFromItem(from, 0, 0);
        closeCards();
        popup.spot = Qt.rect(p.x, p.y, from.width, from.height);
        popup.visible = !was;
    }

    LazyLoader {
        id: browser
        property string kind: "image"
        active: false
        FileBrowserSurfaceModal {
            browserTitle: browser.kind === "image" ? "Insert image" : browser.kind === "copy" ? "Save a copy" : "Open file"
            bucket: "duxpad_" + browser.kind
            mode: browser.kind === "copy" ? "save" : "open"
            multiple: browser.kind === "image"
            filters: browser.kind === "image" ? panel.imageTypes.map(t => "*." + t) : []
            defaultName: (panel.store.currentTab?.title ?? "note").replace(/[\/\n]/g, " ").slice(0, 80) + ".md"
            onAccepted: paths => {
                if (browser.kind === "copy") {
                    if (!panel.store.files.write(paths[0], edit.save()))
                        ToastService.showError("Duxpad", "Could not save the copy");
                } else if (browser.kind === "image") {
                    for (const p of paths)
                        edit.controller.insertImageFile(p);
                } else {
                    panel.store.openFile(paths[0]);
                }
            }
            onDialogClosed: Qt.callLater(() => {
                browser.active = false;
                panel.focusEditor();
            })
        }
        onActiveChanged: {
            if (!panel.slideout)
                return;
            panel.slideout.suppressOverlayLayer = active;
            panel.slideout.hoverDismissSuspended = active;
        }
    }

    // ---- layout

    Column {
        id: head
        width: parent.width
        spacing: Theme.spacingS

        Tabs {
            id: tabs
            width: parent.width
            store: panel.store
            onSwitched: index => { panel.commit(); panel.store.select(index); panel.focusEditor(); }
            onClosed: index => panel.closeTab(index)
            onAdded: { panel.commit(); panel.store.newNote(); }
            onDone: panel.focusEditor()
        }
        Toolbar {
            id: tools
            width: parent.width
            controller: edit.controller
            full: panel.options.formatButtons ?? true
            enabled: panel.problem === ""
            onActed: panel.focusEditor()
            onLinkRequested: panel.editLink()
            onImageRequested: panel.pickImage()
            onFindRequested: find.item?.visible ? find.item.close() : find.get().open(edit.selectedText)
            onColorRequested: from => panel.toggleCard(colors.get(), from)
            onTableRequested: from => {
                if (s.table) {
                    tableMenu.get().openAt(from.mapToItem(panel, 0, 0).x - 120, from.mapToItem(panel, 0, from.height + Theme.spacingXS).y);
                    return;
                }
                panel.toggleCard(sizes.get(), from);
            }
            onMoreRequested: from => {
                const menu = moreMenu.get();
                menu.openAt(panel.width - menu.width, from.mapToItem(panel, 0, from.height + Theme.spacingXS).y);
            }
        }
        // Empty until needed, and an empty column takes no room.
        Column { id: findHome; width: parent.width }
        Column { id: bannerHome; width: parent.width }
        Later {
            id: find
            home: findHome
            source: FindBar {
                width: parent.width
                controller: edit.controller
                onShown: (start, end) => { edit.select(start, end); panel.reveal(start); }
                onClosed: panel.focusEditor()
            }
        }
        Later {
            id: conflictBanner
            home: bannerHome
            source: Banner {
                width: parent.width
                message: panel.conflicted ? "This note changed on disk while you were editing it." : ""
                primary: "Keep mine"
                secondary: "Load the other version"
                onPrimaryChosen: { panel.commit(); panel.store.resolveConflict(true); panel.focusEditor(); }
                onSecondaryChosen: { panel.dirty = false; panel.store.resolveConflict(false); panel.show(); }
            }
        }
        Later {
            id: problemBanner
            home: bannerHome
            source: Banner {
                width: parent.width
                readonly property var text: ({
                        "missing": "This file no longer exists.",
                        "binary": "This is not a text file.",
                        "unreadable": "This file can't be read.",
                        "notfile": "This is not a regular file.",
                        "huge": "This file is too large to open here.",
                        "heavy": "This file has paragraphs so long that showing them would freeze the panel.",
                        "altered": "This file mixes line endings or has unusual characters. Editing it here will change those.",
                        "large": "This file is large and may be slow to edit."
                    })
                message: panel.problem ? text[panel.problem] ?? "This file can't be opened." : ""
                primary: panel.problem === "large" || panel.problem === "altered" ? "Open anyway" : ""
                secondary: "Close tab"
                onPrimaryChosen: panel.show(true)
                onSecondaryChosen: panel.store.close(panel.store.current)
            }
        }
    }

    function closeTab(index) {
        commit();
        store.close(index);
    }
    // Scrolls so the given position is in view.
    function reveal(position) {
        const r = edit.positionToRectangle(position), pad = Theme.spacingXL;
        const max = Math.max(0, flick.contentHeight - flick.height);
        if (r.y - pad < flick.contentY)
            flick.contentY = Math.max(0, r.y - pad);
        else if (r.y + r.height + pad > flick.contentY + flick.height)
            flick.contentY = Math.min(max, r.y + r.height + pad - flick.height);
    }

    Item {
        id: card
        anchors.top: head.bottom
        anchors.topMargin: Theme.spacingS
        anchors.bottom: parent.bottom
        width: parent.width

        DFlickable {
            id: flick
            anchors.fill: parent
            clip: true
            contentWidth: width
            contentHeight: edit.height
            interactive: !edit.dragging
            visible: panel.problem === ""

            EditorCore {
                id: edit
                objectName: "duxpadEditor"
                width: flick.width - Theme.spacingM
                height: Math.max(implicitHeight + Theme.spacingXL, flick.height)
                focus: true
                visibleArea: Qt.rect(0, flick.contentY, flick.width, flick.height)
                font.family: panel.options.fontFamily || Theme.fontFamily
                font.pixelSize: panel.options.fontSize ?? 15
                color: Theme.surfaceText
                selectionColor: Theme.withAlpha(Theme.primary, 0.35)
                selectedTextColor: Theme.surfaceText
                accent: Theme.primary
                quoteColor: Theme.withAlpha(Theme.primary, 0.6)
                codeSurface: Theme.withAlpha(Theme.surfaceText, 0.07)
                lineColor: Theme.withAlpha(Theme.outline, 0.6)
                boxRadius: Theme.cornerRadius
                barWidth: Theme.spacingXS
                barRadius: Theme.cornerRadiusXXS
                ruleWidth: Theme.dividerWidth
                frameWidth: Theme.outlineWidthFocused
                gripSize: Theme.iconSizeSmall
                look: ({
                        line: Theme.withAlpha(Theme.outline, 0.6),
                        text: Theme.surfaceText,
                        link: Theme.primary,
                        dim: Theme.surfaceTextMedium,
                        codeText: Theme.surfaceText,
                        codeBg: Theme.withAlpha(Theme.surfaceText, 0.1),
                        mark: Theme.withAlpha(Theme.warning, 0.35),
                        found: Theme.withAlpha(Theme.primary, 0.4),
                        mono: panel.options.monoFontFamily || Theme.monoFontFamily,
                        size: panel.options.fontSize ?? 15
                    })

                onEdited: {
                    panel.dirty = true;
                    commitTimer.restart();
                    if (!longestWait.running)
                        longestWait.start();
                    if (!linkCard.item?.editing)
                        linkCard.item?.hide();
                }
                onCursorRectangleChanged: if (activeFocus) panel.reveal(cursorPosition)
                onLinkRequested: panel.editLink()
                onLinkOpened: href => panel.openLink(href)
                onFindRequested: find.get().open(selectedText)
                onMenuRequested: (x, y) => {
                    const p = panel.mapFromItem(edit, x, y);
                    if (selectionStart === selectionEnd)
                        cursorPosition = positionAt(x, y);
                    const menu = contextMenu.get();
                    menu.openAt(Math.min(p.x, panel.width - menu.width), p.y);
                }
                onEscapePressed: {
                    if (linkCard.item?.visible || colors.item?.visible || sizes.item?.visible)
                        panel.closeCards();
                    else if (find.item?.visible)
                        find.item.close();
                    else
                        panel.slideout?.hide();
                }
                onKeyOffered: event => {
                    colors.item?.handleKey(event);
                    if (!event.accepted)
                        slash.item?.handleKey(event);
                    if (event.accepted || !(event.modifiers & Qt.ControlModifier))
                        return;
                    const count = panel.store.tabs.length, shift = event.modifiers & Qt.ShiftModifier;
                    if (shift && event.key === Qt.Key_C && !controller.plain) {
                        panel.closeCards();
                        const r = cursorRectangle, popup = colors.get();
                        popup.spot = Qt.rect(r.x, r.y - flick.contentY, 1, r.height);
                        popup.visible = true;
                    } else if (event.key === Qt.Key_Backtab || shift && event.key === Qt.Key_Tab)
                        tabs.switched((panel.store.current + count - 1) % count);
                    else if (shift)
                        return;
                    else if (event.key === Qt.Key_T)
                        tabs.added();
                    else if (event.key === Qt.Key_W)
                        panel.closeTab(panel.store.current);
                    else if (event.key === Qt.Key_S)
                        panel.saveNow();
                    else if (event.key === Qt.Key_O)
                        panel.browse("open");
                    else if (event.key === Qt.Key_Tab)
                        tabs.switched((panel.store.current + 1) % count);
                    else
                        return;
                    event.accepted = true;
                }
                onHoveredLinkChanged: hoverTimer.restart()

                Connections {
                    target: edit.controller
                    function onImageFailed(reason) {
                        ToastService.showError("Duxpad", reason);
                    }
                }
                HoverHandler {
                    id: pointer
                }
            }
        }

        StyledText {
            visible: edit.length === 0 && panel.problem === ""
            x: Theme.spacingXXS
            text: "Write something, or type / for more"
            color: Theme.withAlpha(Theme.surfaceText, 0.4)
            font.family: edit.font.family
            font.pixelSize: edit.font.pixelSize
        }

        // Link card appears after resting on a link and leaves when the pointer does.
        Timer {
            id: hoverTimer
            interval: 450
            onTriggered: {
                if (linkCard.item?.editing)
                    return;
                if (!edit.hoveredLink) {
                    if (!linkCard.item?.hovered)
                        linkCard.item?.hide();
                    return;
                }
                const at = edit.positionAt(pointer.point.position.x, pointer.point.position.y);
                const link = edit.controller.linkAt(at);
                if (!link.href)
                    return;
                const r = edit.positionToRectangle(link.start), p = card.mapFromItem(edit, r.x, r.y);
                linkCard.get().show(Qt.rect(p.x, p.y, 1, r.height), link);
            }
        }

        Later {
            id: linkCard
            home: card
            source: LinkCard {
                // "edit" alone would be this card's own function.
                onHoveredChanged: if (!hovered) hoverTimer.restart()
                onOpenRequested: href => panel.openLink(href)
                onApplied: (start, end, href, text) => panel.editor.controller.setLink(start, end, href, text)
                onRemoved: position => { panel.editor.controller.removeLink(position); panel.focusEditor(); }
                onClosed: panel.focusEditor()
            }
        }

        Later {
            id: slash
            home: card
            source: SlashMenu {
                query: panel.slashText
                spot: { const r = edit.cursorRectangle; return Qt.rect(r.x, r.y - flick.contentY, 1, r.height); }
                onChosen: action => panel.insert(action)
            }
        }

        Later {
            id: colors
            home: card
            source: Card {
                id: swatchCard
                property int index: 0
                readonly property var values: ["", "#e5484d", "#f76b15", "#d6a100", "#30a46c", "#0090ff", "#8e4ec6", "#e93d82", "#8d8d8d"]
                visible: false
                onVisibleChanged: index = 0
                function pick(value) {
                    edit.controller.setColor(value);
                    visible = false;
                    panel.focusEditor();
                }
                function handleKey(event) {
                    if (!visible)
                        return;
                    if (event.key === Qt.Key_Right || event.key === Qt.Key_Left)
                        index = (index + (event.key === Qt.Key_Right ? 1 : values.length - 1)) % values.length;
                    else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                        pick(values[index]);
                    else
                        return;
                    event.accepted = true;
                }
                width: swatches.width + Theme.spacingS * 2
                height: swatches.height + Theme.spacingS * 2
                Row {
                    id: swatches
                    x: Theme.spacingS
                    y: Theme.spacingS
                    spacing: Theme.spacingXS
                    Repeater {
                        model: swatchCard.values
                        delegate: Rectangle {
                            required property string modelData
                            required property int index
                            width: Theme.iconSize
                            height: width
                            radius: Theme.cornerRadiusFull
                            color: modelData || "transparent"
                            border.width: index === swatchCard.index ? Theme.outlineWidthFocused : modelData ? 0 : Theme.outlineWidth
                            border.color: index === swatchCard.index ? Theme.surfaceText : Theme.outline
                            DIcon { visible: !modelData; anchors.centerIn: parent; name: "format_color_reset"; size: Theme.iconSizeSmall; color: Theme.surfaceText }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: swatchCard.pick(modelData)
                            }
                        }
                    }
                }
            }
        }

        Later {
            id: sizes
            home: card
            source: Card {
                id: sizeCard
                property int rows: 0
                property int columns: 0
                visible: false
                width: grid.width + Theme.spacingS * 2
                height: grid.height + label.height + Theme.spacingS * 3
                Grid {
                    id: grid
                    x: Theme.spacingS
                    y: Theme.spacingS
                    columns: 8
                    spacing: Theme.spacingXXS
                    Repeater {
                        model: 64
                        delegate: Rectangle {
                            required property int index
                            readonly property int row: Math.floor(index / 8) + 1
                            readonly property int column: index % 8 + 1
                            readonly property bool on: row <= sizeCard.rows && column <= sizeCard.columns
                            width: Theme.iconSizeMedium
                            height: width
                            radius: Theme.cornerRadiusXXS
                            color: on ? Theme.primary : "transparent"
                            border.width: Theme.outlineWidth
                            border.color: on ? Theme.primary : Theme.outline
                            MouseArea {
                                anchors.fill: parent
                                hoverEnabled: true
                                onEntered: { sizeCard.rows = row; sizeCard.columns = column; }
                                onClicked: { edit.controller.insertTable(row, column); sizeCard.visible = false; panel.focusEditor(); }
                            }
                        }
                    }
                }
                StyledText {
                    id: label
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: grid.y + grid.height + Theme.spacingS
                    text: sizeCard.columns ? sizeCard.columns + " × " + sizeCard.rows : "Table size"
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.surfaceVariantText
                }
            }
        }
    }

    DropArea {
        anchors.fill: card
        onEntered: drag => drag.accepted = drag.hasUrls || drag.hasText
        onDropped: drop => {
            const p = edit.mapFromItem(this, drop.x, drop.y), files = drop.urls.filter(u => u.toString().startsWith("file:"));
            edit.cursorPosition = edit.positionAt(p.x, p.y);
            if (files.length)
                panel.addFiles(files);
            else if (/^https?:\/\/\S+$/.test(drop.text.trim()) && !edit.controller.plain)
                edit.controller.setLink(edit.cursorPosition, edit.cursorPosition, drop.text.trim(), drop.text.trim());
            else if (drop.hasText)
                edit.insert(edit.cursorPosition, drop.text);
            drop.accept();
        }
    }

    // One-line notice after closing a tab.
    Later {
        id: closedNotice
        home: panel
        source: Rectangle {
            readonly property var gone: panel.store.lastClosed
            visible: !!gone
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(parent.width, notice.width + Theme.spacingM * 2)
            height: Theme.buttonHeightS
            z: 60
            radius: Theme.cornerRadius
            color: Theme.surfaceContainerHigh
            border.width: Theme.outlineWidth
            border.color: Theme.outlineStrong
            Row {
                id: notice
                anchors.centerIn: parent
                spacing: Theme.spacingS
                StyledText {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(implicitWidth, 220)
                    text: "Closed “" + (panel.store.lastClosed?.tab.title ?? "") + "”"
                    textFormat: Text.PlainText
                    elide: Text.ElideMiddle
                    maximumLineCount: 1
                    wrapMode: Text.NoWrap
                    font.pixelSize: Theme.fontSizeSmall
                    color: Theme.surfaceText
                }
                DButton { text: "Undo"; variant: "text"; buttonHeight: Theme.buttonHeightXS; focusPolicy: Qt.NoFocus; onClicked: panel.store.reopen() }
                ToolButton { anchors.verticalCenter: parent.verticalCenter; iconName: "close"; onClicked: panel.store.lastClosed = null }
            }
            Timer {
                running: parent.visible
                interval: 8000
                onTriggered: panel.store.lastClosed = null
            }
        }
    }

    // ---- menus

    component Act: DMenuItem {
        property var run: null
        property var owner: null
        onClicked: {
            owner.close();
            run();
        }
    }
    component TableAct: Act {
        required property string act
        visible: !!edit.controller.state.table
        run: () => edit.controller.tableAction(act)
    }

    Later {
        id: tableMenu
        home: panel
        source: DMenu {
            id: tableRows
            parent: panel
            onClosed: panel.focusEditor()
            TableAct { owner: tableRows; act: "rowAbove"; text: "Insert row above"; iconName: "add_row_above" }
            TableAct { owner: tableRows; act: "rowBelow"; text: "Insert row below"; iconName: "add_row_below" }
            TableAct { owner: tableRows; act: "columnLeft"; text: "Insert column left"; iconName: "add_column_left" }
            TableAct { owner: tableRows; act: "columnRight"; text: "Insert column right"; iconName: "add_column_right" }
            TableAct { owner: tableRows; act: "left"; text: "Align column left"; iconName: "format_align_left" }
            TableAct { owner: tableRows; act: "center"; text: "Align column center"; iconName: "format_align_center" }
            TableAct { owner: tableRows; act: "right"; text: "Align column right"; iconName: "format_align_right" }
            TableAct { owner: tableRows; act: "removeRow"; text: "Delete row"; iconName: "delete" }
            TableAct { owner: tableRows; act: "removeColumn"; text: "Delete column"; iconName: "delete" }
            TableAct { owner: tableRows; act: "remove"; text: "Delete table"; iconName: "delete"; danger: true }
        }
    }
    Later {
        id: contextMenu
        home: panel
        source: DMenu {
            id: contextRows
            parent: panel
            readonly property bool selected: edit.selectionStart !== edit.selectionEnd
            onClosed: panel.focusEditor()
            Act { owner: contextRows; text: "Cut"; iconName: "content_cut"; shortcutText: "Ctrl+X"; enabled: contextRows.selected; run: () => edit.controller.copy(true) }
            Act { owner: contextRows; text: "Copy"; iconName: "content_copy"; shortcutText: "Ctrl+C"; enabled: contextRows.selected; run: () => edit.controller.copy(false) }
            Act { owner: contextRows; text: "Paste"; iconName: "content_paste"; shortcutText: "Ctrl+V"; run: () => edit.controller.paste(false) }
            Act { owner: contextRows; text: "Paste as plain text"; iconName: "content_paste_go"; shortcutText: "Ctrl+Shift+V"; run: () => edit.controller.paste(true) }
            Act { owner: contextRows; text: "Clear formatting"; iconName: "format_clear"; visible: !edit.controller.plain; enabled: contextRows.selected; run: () => edit.controller.clearFormat() }
            Act { owner: contextRows; text: "Table…"; iconName: "table"; visible: !!edit.controller.state.table; run: () => tableMenu.get().openAt(contextRows.x, contextRows.y) }
            Act { owner: contextRows; text: "Original image size"; iconName: "aspect_ratio"; visible: edit.selectedImage >= 0; run: () => edit.controller.setImageWidth(edit.selectedImage, 0) }
            Act { owner: contextRows; text: "Select all"; iconName: "select_all"; shortcutText: "Ctrl+A"; run: () => edit.selectAll() }
        }
    }
    Later {
        id: moreMenu
        home: panel
        source: DMenu {
            id: moreRows
            parent: panel
            onClosed: panel.focusEditor()
            Act { owner: moreRows; text: "Open file…"; iconName: "folder_open"; shortcutText: "Ctrl+O"; run: () => panel.browse("open") }
            Act { owner: moreRows; text: "Save a copy…"; iconName: "save_as"; run: () => panel.browse("copy") }
            Act { owner: moreRows; text: "Settings…"; iconName: "settings"; run: () => PopoutService.openSettingsWithTab("plugin:duxpad") }
            Act {
                owner: moreRows
                text: "Import from the old notepad"
                iconName: "download"
                run: () => {
                    panel.commit();
                    const n = panel.store.importNotepad();
                    ToastService.showInfo("Duxpad", n ? "Imported " + n + (n === 1 ? " note" : " notes") : "Nothing new to import");
                }
            }
            Act {
                owner: moreRows
                text: "Remove unused images"
                iconName: "cleaning_services"
                run: () => {
                    panel.commit();
                    const n = panel.store.cleanImages();
                    ToastService.showInfo("Duxpad", n ? "Moved " + n + (n === 1 ? " image" : " images") + " to the trash" : "No unused images");
                }
            }
        }
    }
}
