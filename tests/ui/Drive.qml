import QtQuick
import QtTest
import Quickshell
import qs.Common

TestCase {
    id: t
    property var panel; property var other; property var notes; property var page; property var slide; property var options; property string out
    readonly property var ed: panel.editor
    property int bad: 0
    QtObject {
        id: service
        property var saved: ({})
        signal pluginDataChanged(string id)
        function loadPluginData(id, key, fallback) { return saved[key] ?? fallback; }
        function savePluginData(id, key, value) { saved = Object.assign({}, saved, { [key]: value }); pluginDataChanged(id); }
    }
    property int good: 0
    when: false
    Component.onCompleted: starter.start()
    Timer { id: starter; interval: 800; onTriggered: t.all() }

    function ok(cond, what) { if (cond) good++; else { bad++; console.log("BAD", what); } }
    function eq(a, b, what) { ok(a === b, what + ": got " + JSON.stringify(a) + ", expected " + JSON.stringify(b)); }
    function shot(name) { let done = false; page.parent.grabToImage(r => { r.saveToFile(out + "/" + name + ".png"); done = true; }); for (let i = 0; i < 40 && !done; i++) t.wait(25); }
    // every item below `item` that passes the test
    function all_(item, test, found) { found = found || []; for (const c of item.children) { if (!c.visible) continue; if (test(c)) found.push(c); all_(c, test, found); } return found; }
    function button(tip) { const b = all_(panel, c => typeof c.tooltipText === "string" && c.tooltipText.startsWith(tip))[0]; if (!b) ok(false, "no button " + tip); return b; }
    function click(item) { t.mouseClick(item, item.width / 2, item.height / 2); t.wait(30); }
    function press(tip) { const b = button(tip); if (b) click(b); }
    function labelled(text, root) { return all_(root || panel, c => c.text === text && c.clicked !== undefined)[0]; }
    function type(s) { for (const ch of s) t.keyClick(ch); t.wait(20); }
    function key(k, m) { t.keyClick(k, m || Qt.NoModifier); t.wait(20); }
    function fresh(md) { if (notes.tabs.length > 6) notes.close(notes.current); notes.newNote(md || ""); t.wait(60); ed.cursorPosition = 0; ed.forceActiveFocus(); t.wait(20); }
    function md() { return ed.save().replace(/\n$/, ""); }
    function select(word) { const p = ed.getText(0, ed.length).indexOf(word); ed.select(p, p + word.length); t.wait(20); }
    function menuRow(text) { let win = panel.Window.window, row = null; const o = win.contentItem.parent ?? win.contentItem; row = all_(win.contentItem, c => c.text === text && c.iconName !== undefined)[0]; if (!row) ok(false, "no menu row " + text); return row; }

    function all() {
        const only = Quickshell.env("ONLY");
        for (const name of only ? only.split(",") : ["formats", "checkbox", "slash", "links", "tables", "images", "find", "tabs", "sync", "outside", "settings", "appearance", "steady", "theme", "keys", "prepared"]) {
            try { t["go_" + name](); } catch (e) { bad++; console.log("BAD", name, e, e.stack); }
            console.log("RAN", name);
        }
        console.log("RESULT", good, "passed", bad, "failed");
        console.log("DONE");
    }

    function go_formats() {
        const f = [["Bold", "**two**"], ["Italic", "*two*"], ["Underline", "<u>two</u>"], ["Strikethrough", "~~two~~"], ["Highlight", "<mark>two</mark>"], ["Code", "`two`"]];
        for (const [tip, want] of f) {
            fresh("one two three"); select("two"); press(tip); eq(md(), "one " + want + " three", tip); ok(ed.activeFocus, tip + " keeps focus");
            press(tip); eq(md(), "one two three", tip + " off"); press("Undo"); press("Undo"); eq(md(), "one two three", tip + " undone"); ok(!ed.controller.state.canUndo, tip + " is one step");
        }
        const b = [["Heading 1", "# word"], ["Heading 2", "## word"], ["Heading 3", "### word"], ["Bulleted", "- word"], ["Numbered", "1. word"], ["Checklist", "- [ ] word"], ["Quote", "> word"], ["Code block", "```\nword\n```"]];
        for (const [tip, want] of b) {
            fresh("word"); press(tip); eq(md(), want, tip); ok(button(tip).on, tip + " lights up"); press(tip); eq(md(), "word", tip + " off"); press("Undo"); eq(md(), want, tip + " undo"); press("Undo"); eq(md(), "word", tip + " undo 2");
        }
        fresh("one two"); select("two"); press("Text color");
        const sw = all_(panel, c => c.modelData === "#30a46c")[0]; ok(!!sw, "swatches show"); shot("colors"); click(sw); eq(md(), 'one <span style="color:#30a46c">two</span>', "colour");
        select("two"); press("Text color"); click(all_(panel, c => c.modelData === "" && c.border !== undefined)[0]); eq(md(), "one two", "colour cleared");
        fresh("top"); ed.cursorPosition = 3; press("Divider"); ok(/^top\n\n(\*\*\*|---)/.test(md()), "divider " + md());
    }
    function go_checkbox() {
        fresh("- [ ] hello"); const r = ed.positionToRectangle(0); for (const x of [r.x - 14, r.x - 8]) { t.mouseClick(ed, x, r.y + r.height / 2); t.wait(30); eq(md(), "- [x] hello", "box click"); t.mouseClick(ed, x, r.y + r.height / 2); t.wait(30); eq(md(), "- [ ] hello", "box click again"); }
        t.mouseClick(ed, r.x + 5, r.y + r.height / 2); eq(md(), "- [ ] hello", "text click");
    }
    function go_slash() {
        fresh(); type("/"); key(Qt.Key_Up); t.wait(300); shot("slash-end");
        const last = all_(panel, c => c.modelData?.action === "divider")[0], box = last?.ListView.view; ok(!!last && last.mapToItem(box, 0, last.height).y <= box.height + 1, "the last row is in view"); key(Qt.Key_Escape);
        const cases = [["h1", "# x"], ["heading 2", "## x"], ["h3", "### x"], ["todo", "- [ ] x"], ["bul", "- x"], ["num", "1. x"], ["quote", "> x"], ["snip", "```\nx\n```"], ["text", "x"]];
        for (const [q, want] of cases) { fresh(); type("/" + q); key(Qt.Key_Return); type("x"); eq(md(), want, "/" + q); }
        fresh(); type("/table"); key(Qt.Key_Return); type("x"); ok(md().startsWith("| x"), "/table " + md());
        fresh(); type("/div"); key(Qt.Key_Return); type("x"); ok(/^---\n\nx$|^\*\*\*\n\nx$/.test(md()), "/divider " + md());
        fresh(); type("/"); shot("slash"); key(Qt.Key_Down); key(Qt.Key_Down); key(Qt.Key_Up); key(Qt.Key_Tab); type("x"); eq(md(), "# x", "arrow keys");
        fresh(); type("a /h1"); key(Qt.Key_Escape); ok(slide.isVisible, "escape only closes the menu"); key(Qt.Key_Return); eq(md().trim(), "a /h1", "dismissed menu lets Enter through");
        fresh(); type("/link"); key(Qt.Key_Return); t.wait(50); type("site"); key(Qt.Key_Tab); type("a.bc/d"); key(Qt.Key_Return); eq(md(), "[site](https://a.bc/d)", "/link by keyboard"); ok(ed.activeFocus, "focus back");
        fresh(); type("/image"); key(Qt.Key_Return); ok(panel.slideout.suppressOverlayLayer, "/image opens the browser");
    }
    function go_links() {
        fresh("see word here"); select("word"); key(Qt.Key_K, Qt.ControlModifier); t.wait(50); shot("link-edit"); type("https://x.y"); key(Qt.Key_Return); eq(md(), "see [word](https://x.y) here", "add link");
        ed.cursorPosition = 6; key(Qt.Key_K, Qt.ControlModifier); t.wait(50); const save = labelled("Save"); type("https://new.z"); click(save); eq(md(), "see [word](https://new.z) here", "edit link");
        const r = ed.positionToRectangle(6); t.mouseMove(ed, r.x, r.y + 5); t.mouseMove(ed, r.x + 1, r.y + 6); t.wait(600); shot("link-card"); press("Remove link"); eq(md(), "see word here", "remove link");
        fresh(); type("go https://q.w now"); eq(md(), "go <https://q.w> now", "typed URL");
    }
    function go_tables() {
        fresh(); press("Table"); const cell = all_(panel, c => c.row === 2 && c.column === 3)[0]; ok(!!cell, "size picker shows"); t.mouseMove(cell, 5, 5); t.wait(20); shot("table-size"); click(cell);
        ok(ed.controller.state.table, "caret in table"); type("a"); key(Qt.Key_Tab); type("b"); eq(md().split("\n").length, 3, "2 rows\n" + md()); eq(md().split("\n")[0].split("|").length, 5, "3 columns");
        const act = text => { press("Table"); t.wait(250); if (text === "Insert row above") shot("table-menu"); const r = menuRow(text); if (r) { click(r); t.wait(250); } };
        const steps = ["Insert row above", "Insert row below", "Insert column left", "Insert column right", "Align column center", "Delete row", "Delete column", "Delete table"];
        for (const s of steps) { const before = md(); act(s); const after = md(); ok(before !== after, s + " does something"); press("Undo"); eq(md(), before, s + " undoes in one step"); press("Redo"); eq(md(), after, s + " redo"); ok(ed.activeFocus, s + " keeps focus"); }
    }
    function go_images() {
        fresh("text"); ed.cursorPosition = 4; const a = Qt.resolvedUrl("a.png").toString(); panel.addFiles([a]); t.wait(150); ok(/^text\s*!\[\]\(\.\.\/assets\/[0-9a-f]+\.png\)$/.test(md()), "image added " + md());
        eq(notes.files.list(notes.assetsDir).length, 1, "one asset"); panel.addFiles([a]); eq(notes.files.list(notes.assetsDir).length, 1, "same image stored once"); t.wait(300); shot("image"); eq(notes.lastError, "", "no error");
        panel.commit(); notes.flush(); ok(notes.files.read(notes.currentTab.path).text.includes("assets/"), "image saved in the note");
    }
    function go_find() {
        fresh("apple one\n\n| h | Apple |\n| --- | --- |\n| x | an apple |\n\n" + "filler\n\n".repeat(60) + "last apple"); key(Qt.Key_F, Qt.ControlModifier); type("apple"); t.wait(50); shot("find");
        ok(all_(panel, c => c.text === "1/4").length > 0, "count"); key(Qt.Key_Return); key(Qt.Key_Return); eq(ed.selectedText, "apple", "selected"); ok(ed.controller.state.table, "inside the table"); key(Qt.Key_Return); ok(all_(panel, c => c.text === "4/4").length > 0, "4/4"); t.wait(50);
        const r = ed.positionToRectangle(ed.selectionStart), y = ed.mapToItem(panel, 0, r.y).y; ok(y > 0 && y < panel.height, "scrolled to it " + y); key(Qt.Key_Return, Qt.ShiftModifier); ok(all_(panel, c => c.text === "3/4").length > 0, "back");
        key(Qt.Key_Escape); ok(ed.activeFocus && slide.isVisible, "escape closes find"); key(Qt.Key_Escape); ok(!slide.isVisible, "escape then closes the panel"); slide.isVisible = true; t.wait(50); ok(ed.activeFocus, "focus on reopen");
    }
    function go_tabs() {
        while (notes.tabs.length > 1) notes.close(0); notes.lastClosed = null;
        fresh("# My title\n\ntext"); key(Qt.Key_End); type("!"); t.wait(350); eq(notes.currentTab.title, "My title!", "title from heading");
        const n = notes.tabs.length; press("New note"); eq(notes.tabs.length, n + 1, "new"); type("abc"); t.wait(350); eq(notes.currentTab.title, "abc", "title from line");
        const tab = i => all_(panel, c => c.note !== undefined && c.index === i && c.renaming !== undefined)[0];
        click(tab(n - 1)); eq(notes.currentTab.title, "My title!", "switch by click"); ok(ed.activeFocus, "focus after switch");
        t.mouseDoubleClickSequence(tab(n - 1), 20, 10); t.wait(80); type("Renamed"); shot("rename"); key(Qt.Key_Return); t.wait(50); eq(notes.currentTab.title, "Renamed", "rename"); ok(ed.activeFocus, "focus after rename");
        t.mouseDoubleClickSequence(tab(n - 1), 20, 10); t.wait(80); type("zzz"); key(Qt.Key_Escape); eq(notes.currentTab.title, "Renamed", "rename cancelled"); ok(slide.isVisible, "panel stays");
        const from = tab(n - 1), w = from.width; t.mousePress(from, 20, 10); t.mouseMove(from, 40, 10); t.mouseMove(from, 20 + w, 10); t.wait(30); shot("drag"); t.mouseRelease(from, 20 + w, 10); t.wait(50); eq(notes.tabs[n].title, "Renamed", "reorder by drag"); eq(notes.current, n, "still current");
        ed.cursorPosition = 5; key(Qt.Key_Tab, Qt.ControlModifier); key(Qt.Key_Backtab, Qt.ControlModifier | Qt.ShiftModifier); eq(notes.currentTab.title, "Renamed", "ctrl+tab and back"); eq(ed.cursorPosition, 5, "caret restored");
        const count = notes.tabs.length; key(Qt.Key_W, Qt.ControlModifier); eq(notes.tabs.length, count - 1, "closed"); shot("closed"); const undo = labelled("Undo"); if (undo) click(undo); else ok(false, "no undo"); eq(notes.tabs.length, count, "reopened"); eq(md(), "# My title!\n\ntext", "text back");
    }
    function go_sync() {
        fresh("shared"); eq(other.editor.save(), "shared\n", "other panel follows the tab"); key(Qt.Key_End); type(" more"); t.wait(400); eq(other.editor.save(), "shared more\n", "other panel follows text");
        other.slideout.isVisible = false; type(" yet"); t.wait(400); other.slideout.isVisible = true; t.wait(50); eq(other.editor.save(), "shared more yet\n", "hidden panel catches up"); ok(ed.save() === "shared more yet\n", "same text");
    }
    function go_outside() {
        const dir = notes.dataDir + "/../out", f = dir + "/a.md", odd = "* x\n* y\n\nSetext\n===\n"; notes.files.mkpath(dir); notes.files.write(f, odd); notes.openFile(f); t.wait(100); eq(md(), "- x\n- y\n\n# Setext", "opened"); notes.flush(); eq(notes.files.read(f).text, odd, "untouched");
        ed.cursorPosition = 0; type("q"); notes.files.write(f, "changed elsewhere\n"); t.wait(500); ok(notes.conflict !== null, "conflict seen"); shot("conflict"); eq(notes.files.read(f).text, "changed elsewhere\n", "disk kept");
        const load = labelled("Load the other version"); if (load) click(load); else ok(false, "no banner"); eq(md(), "changed elsewhere", "loaded"); type("w"); notes.files.write(f, "again\n"); t.wait(500); const mine = labelled("Keep mine"); if (mine) click(mine); else ok(false, "no banner 2"); ok(notes.files.read(f).text.includes("w"), "mine kept " + notes.files.read(f).text);
        const big = dir + "/big.txt"; notes.files.write(big, "0123456789\n".repeat(500000)); notes.openFile(big); t.wait(100); eq(panel.problem, "large", "large warning"); shot("large"); notes.close(notes.current); t.wait(50); eq(panel.problem, "", "gone");
        const plain = dir + "/p.txt"; notes.files.write(plain, "# raw\n"); notes.openFile(plain); t.wait(100); ed.cursorPosition = 0; type("*"); t.wait(350); notes.flush(); eq(notes.files.read(plain).text, "*# raw\n", "plain file as typed"); ok(!button("Bold").enabled, "formats off for plain text"); notes.close(notes.current); notes.close(notes.current);
    }
    function go_settings() {
        fresh("size"); options.pluginData = { fontSize: 24, fontFamily: "monospace" }; t.wait(100); eq(ed.font.pixelSize, 24, "size live"); ok(ed.cursorRectangle.height > 24, "text grows " + ed.cursorRectangle.height); shot("settings"); options.pluginData = ({}); t.wait(60); eq(ed.font.pixelSize, 15, "size back");
        const dir = notes.dataDir + "/../out", f = dir + "/s.md"; notes.files.mkpath(dir); notes.files.write(f, "a\n"); notes.autosave = false; notes.openFile(f); t.wait(60); type("b"); t.wait(1200); eq(notes.files.read(f).text, "a\n", "no autosave"); key(Qt.Key_S, Qt.ControlModifier); eq(notes.files.read(f).text, "ba\n", "ctrl+s saves"); notes.autosave = true;
    }
    function go_appearance() {
        fresh("look"); options.pluginData = { formatButtons: false, monoFontFamily: "Some Mono" }; t.wait(100); ok(!all_(panel, c => c.tooltipText === "Bold (Ctrl+B)").length, "formatting buttons hidden"); ok(!!button("More"), "More stays"); eq(ed.look.mono, "Some Mono", "code font"); shot("few-buttons");
        options.pluginData = ({}); t.wait(60); ok(!!button("Bold"), "formatting buttons back");
        const c = Qt.createComponent("duxpad/DuxpadSettings.qml"); if (c.status !== Component.Ready) { ok(false, c.errorString()); return; }
        const p = c.createObject(page, { width: page.width, z: 99, pluginService: service }); page.children[1].visible = false; t.wait(400); shot("settings-page");
        const row = text => all_(p, c => c.isSettingsRow && c.text === text)[0];
        eq(row("Text size").value, 15, "default size"); row("Text size").sliderValueChanged(20); eq(service.saved.fontSize, 20, "size saved"); eq(row("Text size").value, 20, "size shown");
        eq(row("Side").value, "", "side follows the notepad"); row("Side").valueSelected("left"); eq(service.saved.side, "left", "side saved");
        for (const [text, flag, key, n] of [["Custom opacity", "customOpacity", "opacity", 55], ["Custom gap", "customGap", "gap", 12]]) { row(text).toggled(true); eq(service.saved[flag], true, text); ok(service.saved[key] !== undefined, text + " starts from the current value"); row(text).sliderValueChanged(n); eq(service.saved[key], n, text + " saved"); eq(row(text).value, n, text + " shown"); }
        row("Expanded width").sliderValueChanged(1100); eq(service.saved.expandedWidth, 1100, "expanded width"); row("Formatting buttons").toggled(false); eq(service.saved.formatButtons, false, "buttons saved"); eq(row("Formatting buttons").checked, false, "buttons shown");
        t.wait(400); shot("settings-changed"); p.destroy(); page.children[1].visible = true; t.wait(50);
    }
    // A panel made before it is first opened, as the daemon does after the shell starts.
    function go_prepared() {
        notes.newNote("early\n\n" + "line\n\n".repeat(120) + "end\n"); t.wait(60); const id = notes.currentTab.id;
        const c = Qt.createComponent("duxpad/ui/Panel.qml"); if (c.status !== Component.Ready) { ok(false, c.errorString()); return; }
        other.slideout.isVisible = false; slide.isVisible = false;
        const s = late.createObject(t), p = c.createObject(page, { width: 448, height: 700, z: 90, slideout: s, store: notes, plugin: options }); t.wait(80);
        eq(p.editor.save(), notes.open(id).text, "loaded while hidden"); ok(!all_(p, c => c.iconName === "content_cut").length, "menus not made yet");
        const f = notes.currentTab.path; notes.files.write(f, "changed before opening\n"); t.wait(500);
        s.isVisible = true; t.wait(60); eq(p.editor.save(), "changed before opening\n", "first opening shows the newest text"); ok(p.editor.activeFocus, "first opening takes the keyboard");
        p.editor.cursorPosition = 0; type("/"); t.wait(50); ok(all_(p, c => c.modelData?.action === "h1").length > 0, "slash menu on first use"); key(Qt.Key_Escape); key(Qt.Key_Backspace);
        type("q"); t.wait(400); notes.flush(); eq(notes.files.read(f).text, "qchanged before opening\n", "typing is saved");
        p.destroy(); s.destroy(); slide.isVisible = true; other.slideout.isVisible = true; t.wait(60); ed.forceActiveFocus();
    }
    Component { id: late; QtObject { property bool isVisible: false; property bool suppressOverlayLayer; property bool hoverDismissSuspended; signal revealed; function hide() { isVisible = false; } } }
    function go_steady() {
        fresh(); for (let i = 0; i < 70; i++) { t.keyClick("a"); t.wait(50); } const kept = notes.files.read(notes.currentTab.path).text.trim().length; ok(kept > 10, "saved during nonstop typing: " + kept);
    }
    function go_theme() {
        notes.openFile(Qt.resolvedUrl("sample.md").toString()); t.wait(200); shot("dark"); SessionData.setLightMode(true); t.wait(500); shot("light"); ok(ed.color.hslLightness < 0.4, "dark text on light " + ed.color); ok(Theme.isLightMode, "light mode on"); SessionData.setLightMode(false); t.wait(300); notes.close(notes.current);
    }
    function go_keys() {
        fresh("x"); const n = notes.tabs.length; key(Qt.Key_T, Qt.ControlModifier); eq(notes.tabs.length, n + 1, "ctrl+t"); press("More"); t.wait(250); shot("more"); key(Qt.Key_Escape); t.wait(250); ok(ed.activeFocus && slide.isVisible, "menu returns focus");
        const C = Qt.ControlModifier, CS = C | Qt.ShiftModifier;
        for (const [k, m, want] of [[Qt.Key_B, C, "**w**"], [Qt.Key_I, C, "*w*"], [Qt.Key_U, C, "<u>w</u>"], [Qt.Key_E, C, "`w`"], [Qt.Key_S, CS, "~~w~~"], [Qt.Key_H, CS, "<mark>w</mark>"], [Qt.Key_1, C, "# w"], [Qt.Key_2, C, "## w"], [Qt.Key_3, C, "### w"], [Qt.Key_7, CS, "1. w"], [Qt.Key_8, CS, "- w"], [Qt.Key_9, CS, "- [ ] w"]]) { fresh("w"); ed.selectAll(); key(k, m); eq(md(), want, "shortcut"); key(Qt.Key_Z, C); eq(md(), "w", "shortcut undone"); }
        fresh("w"); ed.selectAll(); key(Qt.Key_C, CS); key(Qt.Key_Right); key(Qt.Key_Return); eq(md(), '<span style="color:#e5484d">w</span>', "color by keyboard"); ok(ed.activeFocus, "focus after color");
        fresh("abc def"); t.mouseClick(ed, 10, 8, Qt.RightButton); t.wait(250); shot("context"); const r = menuRow("Select all"); if (r) click(r); t.wait(250); eq(ed.selectedText, "abc def", "select all from menu");
        fresh("a b"); press("Text color"); press("Table"); ok(all_(panel, c => c.text === "Table size").length === 1 && !all_(panel, c => c.modelData === "#30a46c").length, "one card at a time"); press("Table"); ok(!all_(panel, c => c.text === "Table size").length, "table button closes its card");
    }
}
