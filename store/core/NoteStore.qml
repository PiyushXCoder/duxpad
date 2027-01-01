// Notes, tabs and saving. One instance is shared by every screen.
import QtQuick
import "../native"

QtObject {
    id: store

    property string dataDir: (files.env("XDG_DATA_HOME") || files.env("HOME") + "/.local/share") + "/duxpad"
    property string stateDir: (files.env("XDG_STATE_HOME") || files.env("HOME") + "/.local/state") + "/duxpad"
    property string oldNotepadDir: (files.env("XDG_STATE_HOME") || files.env("HOME") + "/.local/state") + "/dms"
    readonly property string notesDir: dataDir + "/notes"
    readonly property string assetsDir: dataDir + "/assets"
    readonly property string sessionPath: stateDir + "/session.json"
    readonly property int largeFileBytes: 1024 * 1024
    property string untitled: "Untitled"
    property bool autosave: true
    property int saveDelay: 700

    // [{ id, title, named, path, outside, plain, cursor, scroll }]
    property var tabs: []
    property int current: 0
    property var currentTab: null // set together with the two above, so nobody sees them out of step
    property bool ready: false

    // Bumped when a note's text changes from outside the editor showing it: { id, source }
    signal textReplaced(var id, var source)
    signal collect() // editors hand over text they have not reported yet
    signal failed(string message)
    signal saved() // one of our own notes, or the list of them, changed on disk

    property var conflict: null      // { id, disk }
    property var lastClosed: null    // { tab, text, index }

    property var _live: ({})         // id -> { text, saved, backedUp }
    property var _imported: []
    property double _lastId: 0

    property Files files: Files {
        onChanged: path => store._diskChanged(path)
    }
    property Timer _saveTimer: Timer {
        interval: store.saveDelay
        onTriggered: store.flush()
    }
    // After a failed save (disk full, folder gone) keep trying; say so only once.
    property bool _failing: false
    property Timer _retryTimer: Timer {
        interval: 10000
        onTriggered: store.flush()
    }
    property Timer _sessionTimer: Timer {
        interval: 400
        onTriggered: store._writeSession()
    }

    function init() {
        if (ready)
            return;
        files.mkpath(notesDir);
        files.mkpath(assetsDir);
        files.mkpath(stateDir);
        files.makePrivate(dataDir);
        files.makePrivate(stateDir);
        const session = files.read(sessionPath);
        let data = null;
        if (session.ok) {
            try {
                data = JSON.parse(session.text);
            } catch (e) {}
        }
        if (!data || typeof data !== "object" || !Array.isArray(data.tabs)) {
            data = null;
            files.trash(sessionPath + ".broken");
            files.rename(sessionPath, sessionPath + ".broken");
        }
        let found = [];
        if (data) {
            const paths = {};
            for (const t of data.tabs) {
                if (!t || typeof t.path !== "string" || !t.path.startsWith("/") || paths[t.path])
                    continue;
                paths[t.path] = true;
                const inside = files.folderOf(t.path) === notesDir;
                found.push({
                    id: Number(t.id) || 0,
                    title: String(t.title || untitled),
                    named: !!t.named,
                    path: t.path,
                    outside: !inside, // only our own notes are ever moved to the trash
                    plain: !inside && !!t.plain,
                    cursor: Number(t.cursor) || 0,
                    scroll: Number(t.scroll) || 0
                });
            }
            // Ids tell notes apart when saving, so they must be unique even if the clock went back.
            for (const t of found)
                _lastId = Math.max(_lastId, t.id || 0);
            const seen = {};
            for (const t of found) {
                if (!t.id || seen[t.id])
                    t.id = _newId();
                seen[t.id] = true;
            }
            _imported = Array.isArray(data.imported) ? data.imported : [];
        }
        // A lost session must never hide notes.
        const known = found.map(t => t.path);
        const missing = files.list(notesDir).filter(n => n.endsWith(".md") && !known.includes(notesDir + "/" + n));
        _set(found.concat(missing.map(n => _tab(notesDir + "/" + n, false))), data?.current ?? 0);
        ready = true;
        if (tabs.length === 0)
            newNote();
        _watchCurrent();
    }

    function _newId() {
        _lastId = Math.max(Date.now(), _lastId + 1);
        return _lastId;
    }
    function _fileName(id) {
        return new Date(id).toISOString().replace(/[-:]/g, "").replace(/\..*/, "") + "-" + (id % 100000) + ".md";
    }
    function _tab(path, outside) {
        return {
            id: _newId(),
            title: outside ? files.nameOf(path) : untitled,
            named: outside,
            path: path,
            outside: outside,
            plain: outside && !/\.(md|markdown|mdown)$/i.test(path),
            cursor: 0,
            scroll: 0
        };
    }
    function indexOf(id) {
        return tabs.findIndex(t => t.id === id);
    }
    function folderFor(tab) {
        return tab ? files.folderOf(tab.path) : notesDir;
    }
    function assetsFor(tab) {
        return tab?.outside ? files.folderOf(tab.path) + "/assets" : assetsDir;
    }

    function _set(nextTabs, index) {
        tabs = nextTabs;
        current = Math.max(0, Math.min(nextTabs.length - 1, index));
        currentTab = nextTabs[current] ?? null;
    }
    function _changeTab(index, values) {
        const next = tabs.slice();
        next[index] = Object.assign({}, next[index], values);
        _set(next, current);
        _sessionTimer.restart();
    }
    function _writeSession() {
        _sessionTimer.stop();
        if (!ready)
            return;
        if (!files.write(sessionPath, JSON.stringify({ version: 1, current: current, imported: _imported, tabs: tabs }, null, 2)))
            failed("Could not save the list of notes");
    }
    function _watchCurrent() {
        files.watch(currentTab ? currentTab.path : "");
    }
    onCurrentTabChanged: if (ready) _watchCurrent()

    // ---- reading and writing

    // { ok, text, error } where error is "", "missing", "binary", "unreadable" or "large"
    function open(id, allowLarge) {
        const live = _live[id];
        if (live)
            return { ok: true, text: live.text, error: "" };
        const tab = tabs[indexOf(id)];
        if (!tab)
            return { ok: false, text: "", error: "missing" };
        if (!allowLarge && files.size(tab.path) > largeFileBytes)
            return { ok: false, text: "", error: "large" };
        const r = files.read(tab.path);
        if (!r.ok && r.error === "missing" && !tab.outside) {
            _live[id] = { text: "", saved: "", backedUp: true };
            return { ok: true, text: "", error: "" };
        }
        if (r.ok) {
            const trouble = files.trouble(r.text, tab.plain);
            if (trouble === "heavy" || trouble && !allowLarge)
                return { ok: false, text: "", error: trouble };
        }
        if (r.ok)
            _live[id] = { text: r.text, saved: r.text, backedUp: false };
        return r;
    }
    function isDirty(id) {
        const live = _live[id];
        return !!live && live.text !== live.saved;
    }
    // An editor reports new text; other editors showing the note are told to reload.
    function update(id, text, source, title) {
        const live = _live[id], i = indexOf(id);
        if (!live || i < 0)
            return;
        if (live.text !== text) {
            live.text = text;
            textReplaced(id, source);
            if ((autosave || !tabs[i].outside) && !_saveTimer.running)
                _saveTimer.start(); // not restarted, so steady typing still gets saved
        }
        if (!tabs[i].named && title !== undefined && tabs[i].title !== (title || untitled))
            _changeTab(i, { title: title || untitled });
    }
    function flush(force) {
        _saveTimer.stop();
        for (const tab of tabs)
            if (autosave || !tab.outside || force === tab.id)
                _save(tab);
        if (_sessionTimer.running)
            _writeSession();
    }
    function _save(tab) {
        const live = _live[tab.id];
        if (!live || live.text === live.saved || conflict?.id === tab.id)
            return;
        const disk = files.read(tab.path);
        if (disk.ok ? disk.text !== live.saved : disk.error !== "missing") {
            if (disk.ok && disk.text === live.text) {
                live.saved = live.text;
                return;
            }
            conflict = { id: tab.id, disk: disk.text };
            return;
        }
        if (!live.backedUp) {
            live.backedUp = true;
            if (!tab.outside && disk.ok && live.saved !== "") {
                files.mkpath(dataDir + "/backup");
                files.write(dataDir + "/backup/" + files.nameOf(tab.path), live.saved);
            }
        }
        const text = live.text;
        if (files.write(tab.path, text)) {
            live.saved = text;
            _failing = false;
            if (!tab.outside)
                saved();
        } else {
            if (!_failing)
                failed("Could not save “" + tab.title + "”. Duxpad will keep trying.");
            _failing = true;
            _retryTimer.restart();
        }
    }
    // Puts a copy of text that is about to be let go into the backup folder.
    function _keep(why, tab, text) {
        files.mkpath(dataDir + "/backup");
        if (!files.write(dataDir + "/backup/" + why + "-" + _newId() + "-" + files.nameOf(tab.path), text))
            failed("Could not back up “" + tab.title + "”");
    }
    // For shutting down: whatever could not or should not be saved is kept as a backup.
    function keepUnsaved() {
        for (const tab of tabs)
            if (isDirty(tab.id))
                _keep("unsaved", tab, _live[tab.id].text);
    }
    function _diskChanged(path) {
        collect();
        const tab = tabs.find(t => t.path === path), live = tab ? _live[tab.id] : null;
        if (!live)
            return;
        const disk = files.read(path);
        if (!disk.ok || disk.text === live.saved)
            return;
        if (live.text === live.saved || live.text === disk.text) {
            if (files.trouble(disk.text, tab.plain))
                delete _live[tab.id]; // the panel will explain and ask
            else
                live.text = live.saved = disk.text;
            textReplaced(tab.id, null);
        } else {
            conflict = { id: tab.id, disk: disk.text };
        }
    }
    function resolveConflict(keepMine) {
        const c = conflict, tab = c ? tabs[indexOf(c.id)] : null;
        conflict = null;
        const live = tab ? _live[tab.id] : null;
        if (!live)
            return;
        // The file may have changed again while the banner was up.
        const disk = files.read(tab.path);
        if (keepMine) {
            if (!disk.ok && disk.error !== "missing") {
                conflict = c;
                failed("The file on disk can't be read, so it was not replaced");
                return;
            }
            if (disk.ok)
                _keep("conflict", tab, disk.text);
            live.saved = disk.ok ? disk.text : null;
            _save(tab);
        } else {
            _keep("conflict", tab, live.text);
            delete _live[tab.id]; // read afresh
            textReplaced(tab.id, null);
        }
    }

    // ---- tabs

    function newNote(text) {
        let id = _newId();
        while (files.exists(notesDir + "/" + _fileName(id)))
            id = _newId();
        const tab = _tab(notesDir + "/" + _fileName(id), false);
        tab.id = id;
        _live[id] = { text: text || "", saved: null, backedUp: true };
        _set(tabs.concat([tab]), tabs.length);
        if (files.write(tab.path, text || ""))
            _live[id].saved = text || "";
        else
            failed("Could not create a note");
        _writeSession();
        saved();
        return tab;
    }
    function select(index) {
        if (index < 0 || index >= tabs.length || index === current)
            return;
        flush();
        _set(tabs, index);
        _sessionTimer.restart();
    }
    // Closing one of our own notes moves it to the trash; reopen() brings it back.
    function close(index) {
        const tab = tabs[index];
        if (!tab)
            return;
        flush();
        if (conflict?.id === tab.id)
            conflict = null;
        const text = open(tab.id, true).text, live = _live[tab.id] ?? null;
        if (isDirty(tab.id))
            _keep("unsaved", tab, text);
        if (!tab.outside && files.exists(tab.path)) {
            if (!files.trash(tab.path)) {
                files.mkpath(dataDir + "/deleted");
                if (!files.rename(tab.path, dataDir + "/deleted/" + files.nameOf(tab.path))) {
                    failed("Could not delete “" + tab.title + "”");
                    return;
                }
            }
        }
        lastClosed = text.trim() === "" && !tab.outside ? null : { tab: tab, text: text, index: index, live: live };
        delete _live[tab.id];
        const next = tabs.slice();
        next.splice(index, 1);
        if (next.length === 0) {
            tabs = next;
            newNote();
            return;
        }
        const keep = next.findIndex(t => t.id === currentTab?.id);
        _set(next, keep >= 0 ? keep : index);
        _writeSession();
        saved();
    }
    function reopen() {
        const c = lastClosed;
        lastClosed = null;
        if (!c)
            return;
        if (!c.tab.outside && !files.exists(c.tab.path) && !files.write(c.tab.path, c.text)) {
            failed("Could not restore the note");
            return;
        }
        if (c.live)
            _live[c.tab.id] = c.tab.outside ? c.live : { text: c.text, saved: files.read(c.tab.path).text, backedUp: true };
        const next = tabs.slice(), at = Math.min(c.index, next.length);
        next.splice(at, 0, c.tab);
        _set(next, at);
        _writeSession();
        saved();
    }
    function move(from, to) {
        if (from === to || !tabs[from] || !tabs[to])
            return;
        const was = currentTab.id, next = tabs.slice();
        next.splice(to, 0, next.splice(from, 1)[0]);
        _set(next, next.findIndex(t => t.id === was));
        _writeSession();
    }
    function rename(index, title) {
        const tab = tabs[index], name = (title || "").trim();
        if (!tab || name === tab.title)
            return;
        if (!tab.outside) {
            _changeTab(index, name ? { title: name, named: true } : { named: false });
            saved();
            return;
        }
        if (!name || name.includes("/"))
            return;
        flush();
        const path = files.folderOf(tab.path) + "/" + name;
        if (files.rename(tab.path, path))
            _changeTab(index, { title: name, path: path });
        else
            failed("Could not rename the file");
    }
    function remember(id, cursor, scroll) {
        const i = indexOf(id);
        if (i >= 0 && (tabs[i].cursor !== cursor || tabs[i].scroll !== scroll))
            _changeTab(i, { cursor: cursor, scroll: scroll });
    }
    function openFile(path) {
        if (path.startsWith("file://"))
            path = decodeURIComponent(path.slice(7));
        path = path.startsWith("/") ? files.canonical(path) || path : path;
        const at = tabs.findIndex(t => t.path === path);
        if (at >= 0) {
            select(at);
            return true;
        }
        if (!path.startsWith("/") || !files.exists(path)) {
            failed("File not found: " + path);
            return false;
        }
        flush();
        _set(tabs.concat([_tab(path, true)]), tabs.length);
        _writeSession();
        return true;
    }

    // Shows notes that were just restored from a backup: [{ path, title, named }]
    function adopt(notes) {
        init();
        const next = tabs.slice();
        for (const n of notes) {
            const first = files.read(n.path).text.split("\n").map(l => l.replace(/^[#>\s*-]+/, "").trim()).find(l => l) ?? "";
            const title = n.title || first.slice(0, 60) || untitled, at = next.findIndex(t => t.path === n.path);
            if (at < 0) {
                next.push(Object.assign(_tab(n.path, false), { title: title, named: !!n.named }));
                continue;
            }
            next[at] = Object.assign({}, next[at], { title: title, named: !!n.named });
            if (!isDirty(next[at].id)) {
                delete _live[next[at].id]; // read afresh
                textReplaced(next[at].id, null);
            }
        }
        _set(next, current);
        _writeSession();
        saved();
    }

    // ---- housekeeping

    // Copies tabs from the built-in notepad. Returns how many were added; the originals are only read.
    function importNotepad() {
        const r = files.read(oldNotepadDir + "/notepad-session.json");
        if (!r.ok)
            return 0;
        let old = [];
        try {
            old = JSON.parse(r.text).tabs || [];
        } catch (e) {
            failed("The old notepad's list could not be read");
            return 0;
        }
        const back = currentTab?.id;
        let count = 0;
        for (const t of old) {
            if (_imported.includes(t.id))
                continue;
            if (!t.isTemporary) {
                if (openFile(t.filePath))
                    count++;
                _imported = _imported.concat([t.id]);
                continue;
            }
            const f = files.read(oldNotepadDir + "/" + t.filePath);
            if (!f.ok) {
                failed("Could not read “" + t.title + "” from the old notepad");
                continue;
            }
            _imported = _imported.concat([t.id]);
            if (f.text.trim() === "")
                continue;
            const md = files.plainToMarkdown(f.text);
            if (files.markdownToPlain(md) !== f.text.replace(/\r\n/g, "\n")) {
                failed("“" + t.title + "” could not be copied exactly, so it was skipped");
                continue;
            }
            newNote(md);
            _changeTab(current, { title: t.title, named: true });
            count++;
        }
        const at = indexOf(back);
        if (at >= 0)
            _set(tabs, at);
        _writeSession();
        return count;
    }

    // Moves images no note or backup mentions to the trash. Returns how many.
    function cleanImages() {
        flush();
        let text = lastClosed ? lastClosed.text : "";
        for (const tab of tabs)
            if (tab.outside)
                text += files.read(tab.path).text;
            else if (_live[tab.id])
                text += _live[tab.id].text;
        for (const dir of [notesDir, dataDir + "/backup", dataDir + "/deleted"])
            for (const n of files.list(dir)) {
                const r = files.read(dir + "/" + n);
                if (!r.ok) {
                    failed("“" + n + "” can't be read, so no images were removed");
                    return 0;
                }
                text += r.text;
            }
        let count = 0;
        for (const n of files.list(assetsDir))
            if (!text.includes(n) && files.trash(assetsDir + "/" + n))
                count++;
        return count;
    }
}
