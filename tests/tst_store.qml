import QtQuick
import QtTest
import "core"
import "native"

TestCase {
    id: t
    name: "store"
    property string dir: files.env("HOME")
    Files { id: files }
    Component { id: storeComponent; NoteStore { saveDelay: 60 } }
    SignalSpy { id: replaced; signalName: "textReplaced" }

    function make() { const s = storeComponent.createObject(t); s.init(); replaced.target = s; replaced.clear(); return s; }
    function restart(s) { s.destroy(); wait(20); return make(); }
    function write(s, text, title) { s.open(s.currentTab.id); s.update(s.currentTab.id, text, "a", title); }
    function disk(s) { return files.read(s.currentTab.path).text; }

    function test_1_notesSurviveRestart() {
        let s = make();
        compare(s.tabs.length, 1);
        write(s, "# One\n", "One"); s.newNote(); write(s, "two\n", "two"); s.remember(s.currentTab.id, 3, 12); s.flush();
        s = restart(s);
        compare(s.tabs.map(x => x.title), ["One", "two"]); compare(s.current, 1); compare(s.currentTab.cursor, 3);
        compare(s.open(s.tabs[0].id).text, "# One\n");
        s.destroy();
    }
    function test_2_autosaveWithoutFlush() {
        let s = make(); write(s, "typed\n"); tryVerify(() => disk(s) === "typed\n", 1000);
        const p = s.currentTab.path; compare(files.read(s.dataDir + "/backup/" + files.nameOf(p)).text, "two\n"); s.destroy();
    }
    function test_3_lostSession() {
        files.trash(files.env("XDG_STATE_HOME") + "/duxpad/session.json");
        let s = make(); compare(s.tabs.length, 2); s.destroy();
        files.write(files.env("XDG_STATE_HOME") + "/duxpad/session.json", "{broken"); s = make(); compare(s.tabs.length, 2); s.destroy();
    }
    function test_4_closeAndReopen() {
        let s = make(); s.select(0); const path = s.currentTab.path, text = s.open(s.currentTab.id).text;
        s.close(0); compare(s.tabs.length, 1); verify(!files.exists(path)); s.reopen(); compare(s.tabs.length, 2); compare(files.read(path).text, text); compare(s.current, 0);
        s.move(0, 1); compare(s.current, 1); compare(s.currentTab.path, path); s.rename(1, "Named"); write(s, "zzz\n", "zzz"); compare(s.currentTab.title, "Named");
        while (s.tabs.length > 1) s.close(0); s.close(0); compare(s.tabs.length, 1); compare(s.open(s.currentTab.id).text, ""); s.destroy();
    }
    function test_5_outsideFiles() {
        const md = dir + "/out/a.md", txt = dir + "/out/b.txt", odd = "* x\n* y\n\n\nSetext\n===\n";
        files.write(md, odd); files.write(txt, "  # not a heading\n"); files.write(dir + "/out/c.bin", "a\0b");
        let s = make(); verify(s.openFile(md)); verify(!s.currentTab.plain); s.open(s.currentTab.id); s.flush(); s.close(s.current); compare(files.read(md).text, odd);
        verify(s.openFile("file://" + txt)); verify(s.currentTab.plain); compare(s.assetsFor(s.currentTab), dir + "/out/assets"); compare(s.openFile(dir + "/none.md"), false);
        s.openFile(dir + "/out/c.bin"); s.close(s.current); verify(files.exists(dir + "/out/c.bin")); s.destroy();
    }
    function test_6_conflicts() {
        const f = dir + "/out/x.md"; files.write(f, "base\n"); let s = make(); s.openFile(f); s.open(s.currentTab.id); wait(80);
        files.write(f, "outside\n"); tryCompare(replaced, "count", 1); compare(s.open(s.currentTab.id).text, "outside\n");
        s.saveDelay = 100000; write(s, "mine\n"); files.write(f, "theirs\n"); tryVerify(() => s.conflict !== null); s.flush(); compare(files.read(f).text, "theirs\n");
        s.resolveConflict(true); compare(files.read(f).text, "mine\n"); compare(s.conflict, null);
        write(s, "mine 2\n"); files.write(f, "theirs 2\n"); s.flush(); verify(s.conflict !== null); s.resolveConflict(false); compare(s.open(s.currentTab.id).text, "theirs 2\n"); compare(files.read(f).text, "theirs 2\n"); s.destroy();
    }
    function test_6b_idsStayUnique() {
        const path = files.env("XDG_STATE_HOME") + "/duxpad/session.json"; let s = make(); s.newNote("a\n"); s.newNote("b\n"); s.destroy();
        const d = JSON.parse(files.read(path).text), later = Date.now() + 9e9; for (const x of d.tabs) x.id = later; files.write(path, JSON.stringify(d));
        s = make(); s.newNote("c\n"); compare(new Set(s.tabs.map(x => x.id)).size, s.tabs.length); compare(new Set(s.tabs.map(x => x.path)).size, s.tabs.length); verify(s.currentTab.id > later); while (s.tabs.length > 1) s.close(1); s.destroy();
    }
    function test_7_import() {
        const old = files.env("XDG_STATE_HOME") + "/dms", text = "line one\n  indented *star*\n\n\n- [ ] not a task\n# x\nlast\n", file = dir + "/out/x.md";
        files.write(old + "/notepad-files/u1.txt", text); files.write(old + "/notepad-files/u2.txt", "");
        const session = JSON.stringify({ tabs: [{ id: 1, title: "Mine", filePath: "notepad-files/u1.txt", isTemporary: true }, { id: 2, title: "Empty", filePath: "notepad-files/u2.txt", isTemporary: true }, { id: 3, title: "x.md", filePath: file, isTemporary: false }] });
        files.write(old + "/notepad-session.json", session);
        let s = make(); const n = s.tabs.length; const had = s.tabs.some(x => x.path === file); compare(s.importNotepad(), 2); compare(s.tabs.length, n + (had ? 1 : 2));
        const tab = s.tabs.find(x => x.title === "Mine"); compare(files.markdownToPlain(files.read(tab.path).text), text);
        compare(files.read(old + "/notepad-files/u1.txt").text, text); compare(files.read(old + "/notepad-session.json").text, session); compare(s.importNotepad(), 0);
        s = restart(s); compare(s.importNotepad(), 0); s.destroy();
    }
    function test_8_cleanImages() {
        let s = make(); s.newNote(); files.write(s.assetsDir + "/used.png", "1"); files.write(s.assetsDir + "/old.png", "2"); write(s, "![](../assets/used.png)\n");
        compare(s.cleanImages(), 1); verify(files.exists(s.assetsDir + "/used.png")); verify(!files.exists(s.assetsDir + "/old.png")); s.destroy();
    }
    function backups(s, why) { return files.list(s.dataDir + "/backup").filter(n => n.startsWith(why)).map(n => files.read(s.dataDir + "/backup/" + n).text); }
    function test_9a_refusesWhatWouldFreeze() {
        const lengthy = dir + "/out/lengthy.md", mixed = dir + "/out/mixed.txt"; files.write(lengthy, "word ".repeat(20000)); files.write(mixed, "a\r\nb\n");
        let s = make(); s.openFile(lengthy); compare(s.open(s.currentTab.id, true).error, "heavy"); s.close(s.current); compare(files.size(lengthy), 100000);
        s.openFile(mixed); compare(s.open(s.currentTab.id).error, "altered"); verify(s.open(s.currentTab.id, true).ok); s.flush(); compare(files.read(mixed).text, "a\r\nb\n"); s.close(s.current);
        compare(files.read("/dev/zero").error, "notfile"); compare(files.write("/dev/null", "x"), false); compare(files.read(dir).ok, false); s.destroy();
    }
    function test_9b_diskTurnsMixed() {
        const f = dir + "/out/turn.txt"; files.write(f, "a\n"); let s = make(); s.openFile(f); s.open(s.currentTab.id); wait(80); replaced.clear();
        files.write(f, "a\r\nb\n"); tryCompare(replaced, "count", 1); compare(s.open(s.currentTab.id).error, "altered"); s.close(s.current); s.destroy();
    }
    function test_9c_links() {
        const run = dir + "/out/app.desktop", ok = dir + "/out/a b.txt"; files.write(run, "x"); files.write(ok, "x");
        const go = h => files.linkTarget(h, dir + "/out");
        compare(go("https://a.b/c?d=1#e"), "https://a.b/c?d=1#e"); compare(go("mailto:a@b.c"), "mailto:a@b.c"); verify(go("a b.txt").endsWith("/a%20b.txt")); verify(go("a%20b.txt") !== "");
        for (const bad of ["app.desktop", "file://" + run, "/bin/sh", "/usr/bin/env", "none.txt", "file://host/share/x", "//host/x", "javascript:alert(1)", "ssh://h", "smb://h/x", "steam://run/1", "data:text/html,x"]) compare(go(bad), "", bad);
    }
    function test_9d_hostileSession() {
        const path = files.env("XDG_STATE_HOME") + "/duxpad/session.json", victim = dir + "/out/victim.md"; files.write(victim, "keep\n");
        files.write(path, JSON.stringify({ tabs: [null, 5, { path: 7 }, { path: "rel.md" }, { id: "x", path: victim, outside: false, title: { a: 1 } }, { id: 1, path: victim }], current: "z", imported: 3 }));
        let s = make(); const tab = s.tabs.find(x => x.path === victim); compare(s.tabs.filter(x => x.path === victim).length, 1); verify(tab.outside); s.close(s.tabs.indexOf(tab)); verify(files.exists(victim)); s.destroy();
        for (const odd of ["null", "[]", "3", "{\"tabs\":{}}"]) { files.write(path, odd); s = make(); verify(s.tabs.length > 0, odd); s.destroy(); }
    }
    function test_9e_nothingLost() {
        const f = dir + "/out/keep.md"; files.write(f, "base\n"); let s = make(); s.saveDelay = 100000; s.openFile(f); write(s, "mine\n"); files.write(f, "theirs\n"); s.flush(); verify(s.conflict !== null);
        s.resolveConflict(false); verify(backups(s, "conflict").includes("mine\n")); compare(s.open(s.currentTab.id).text, "theirs\n");
        write(s, "mine 3\n"); files.write(f, "theirs 3\n"); s.flush(); s.resolveConflict(true); verify(backups(s, "conflict").includes("theirs 3\n")); compare(files.read(f).text, "mine 3\n");
        s.autosave = false; write(s, "draft\n"); s.close(s.current); verify(backups(s, "unsaved").includes("draft\n")); s.reopen(); compare(s.open(s.currentTab.id).text, "draft\n"); verify(s.isDirty(s.currentTab.id)); compare(files.read(f).text, "mine 3\n"); s.destroy();
    }
    SignalSpy { id: savedSpy; signalName: "saved" }
    function test_90_adoptRestoredNotes() {
        let s = make(); const count = s.tabs.length, here = s.current;
        const a = s.notesDir + "/20200101T000000-1.md", b = s.notesDir + "/20200101T000000-2.md";
        files.write(a, "# Hello there\n\ntext\n"); files.write(b, "x\n");
        savedSpy.target = s; savedSpy.clear();
        s.adopt([{ path: a, title: "", named: false }, { path: b, title: "Mine", named: true }]);
        compare(s.tabs.length, count + 2); compare(s.current, here); verify(savedSpy.count > 0);
        compare(s.tabs.slice(-2).map(t => [t.title, t.named, t.outside]), [["Hello there", false, false], ["Mine", true, false]]);
        compare(s.open(s.tabs[count + 1].id).text, "x\n");
        s.adopt([{ path: b, title: "Mine", named: true }]); compare(s.tabs.length, count + 2); // not twice
        s = restart(s); compare(s.tabs.length, count + 2); compare(s.tabs[count + 1].title, "Mine");
        s.close(count + 1); s.close(count); s.destroy();
    }
    function test_91_backupStarts() {
        const s = make(), c = Qt.createComponent(Qt.resolvedUrl("core/DriveBackup.qml")); compare(c.errorString(), "");
        const b = c.createObject(t, { store: s }); verify(b); b.destroy(); wait(20); s.destroy();
    }
}
