# Milestones

Each step ends in something usable. `Mod+Shift+N` keeps opening the old notepad until step 6.

## 0. Prove the risky parts
Minimal plugin: panel, `TextEdit`, C++ module.
**Done when**, on the real screen: `dms ipc call duxpad toggle` slides it in with keyboard focus; an image pastes from the clipboard; a table can be inserted; typing in a 5,000-line note has no visible lag.
If the module fails here, stop and revisit the editor choice.

## 1. Safe Markdown
Reader and writer, with tests, before any UI.
**Done when** every sample note survives load → save → load unchanged, including pipes in cells, nested lists, blank lines, underline, colour and image width; random edits under the address sanitiser do not crash.

## 2. Notes and tabs
`NoteStore`, tabs, autosave, conflict banner, `openFile`.
**Done when** notes survive a shell restart; killing the shell mid-typing loses at most the last autosave interval; two screens stay in step.

## 3. Text, lists, checkboxes, links
Toolbar, keys, Markdown shortcuts, theme styling.
**Done when** every v1 text, list and link feature works by keyboard and mouse, undoes in one step, and reads well in light and dark themes.

## 4. Tables
**Done when** a table can be built, edited and saved by keyboard alone, and Enter or paste in a cell can never break it.

## 5. Images
Paste, drag, pick, resize, asset storage.
**Done when** a screenshot pasted into a note is still there, at the same size, after a restart.

## 6. Switch over
`/` menu, find, settings page, import, README, install script.
**Done when** the existing tabs are copied in and checked against the originals; then, with your OK, `Mod+Shift+N` in `~/.config/niri/dms/binds.kdl` is pointed at Duxpad.

## Tests
- **C++ (Qt Test):** round trips, table and list edits
- **QML (`qmltestrunner`, offscreen):** keys, checkbox clicks, shortcuts
- **By hand:** clipboard, drag and drop, focus, two monitors
