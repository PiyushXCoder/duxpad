# Design

## Structure

```
duxpad/
  plugin.json            type: daemon; permissions: settings_read, settings_write, process
  DuxpadDaemon.qml       one DSlideout per screen + IpcHandler "duxpad"
  DuxpadSettings.qml
  ui/                    Panel, Tabs, Toolbar, SlashMenu, LinkCard, FindBar, Banner
  core/                  EditorCore (text surface), NoteStore (tabs, autosave, conflicts, import)
  native/                built .so + qmldir (build output)
  src/                   C++ sources, CMake
  tests/
```

For development, symlink the folder into `~/.config/DankMaterialShell/plugins/`.

**IPC:** `toggle`, `open`, `close`, `expand`, `collapse`, `toggleExpand`, `openFile <path>`, matching the current notepad, plus `newNote`. The shortcut becomes `dms ipc call duxpad toggle`.

**Panel:** `DSlideout` with the notepad's settings (480 px, expanding to 960) and its own `layerNamespace`. Side, gap and transparency follow the notepad's settings unless set on Duxpad's own settings page. The daemon makes the focused screen's panel a few seconds after the shell starts, so the first opening does not wait. Menus, cards, banners and the find bar are made on first use (`Later` in `Panel.qml`); keep it that way, because together they cost more than the rest of the panel. All DMS-specific imports stay in the daemon and a thin wrapper, so a DMS update breaks as little as possible.

## C++ module

| Class | Job |
|---|---|
| `DocumentController` | Attached to the `TextEdit`'s document. Formatting, block types, lists, tables, images, links, and the state the toolbar shows. Each action is one undo step (`beginEditBlock`). |
| `MarkdownReader` | Markdown to document, using md4c. |
| `MarkdownWriter` | Document to Markdown, with correct escaping. |
| `ClipboardBridge` | Reads images, HTML and text from the clipboard; saves images as files. |

Use only public Qt APIs so minor Qt updates do not need a rebuild. In CMake, keep `Q_OBJECT` on its own line or the class is silently not registered.

## Storage

```
~/.local/share/duxpad/notes/<id>.md
~/.local/share/duxpad/assets/<content-hash>.png
~/.local/state/duxpad/session.json      tabs, cursor, scroll
```

- Titles live in the session file with the first heading as the default, so renaming never breaks image links.
- Standard Markdown wherever it exists. Extras use small HTML: `<u>`, `<mark>`, coloured `<span>`. A resized image is `![alt](file.png#width=300)`. Blank lines are kept as empty paragraphs, and front matter is kept as is.
- Unknown HTML or syntax is kept as literal text, never dropped.
- Autosave after a short pause, on tab switch and on panel hide. Writes are atomic.
- If the file changed on disk, show the same keep/reload banner as today.
- Deleted notes go to the trash. Unused images are only removed by an explicit clean-up action.

**Outside files (`openFile`):** `.md` opens rich and is written only after a real edit, since saving can normalise its formatting. Everything else opens as plain text and is saved exactly as typed.

## Google Drive backup

`src/drive.cpp` does all the work, asynchronously, as one object for the whole shell; `core/DriveBackup.qml` connects it to the note store and `ui/DriveCard.qml` shows it in the settings.

- One way, with restore. Two-way sync would need rules for conflicts and deletions, so it is left out.
- Only the `drive.file` permission. Folders are found by private properties, so renaming them in Drive is harmless.
- Runs when saves pause for a minute, every 10 minutes while they don't, and after an hourly look for changes by other apps. With nothing to send, Drive is not contacted.
- Before the first upload of a session, and after any failure, Drive's own list is compared with what we remember. That prevents doubles and notices files removed there.
- If most notes vanish at once, they are not moved to `Deleted`: that looks like an accident.
- Google requires the client secret from desktop apps (checked 2027-01-01), but forbids it in public source code. The release workflow adds it while building, from the repository's secrets.

## Features

**v1**

- **Text:** headings 1–3, bold, italic, underline, strikethrough, inline code, highlight, colour, quotes, code blocks, dividers
- **Lists:** bullets, numbers, checkboxes; Tab / Shift+Tab to nest; Enter on an empty item leaves the list
- **Tables:** size picker, Tab between cells, add/remove rows and columns, header row, column alignment. One line of text per cell, because Markdown tables allow no more.
- **Images:** paste, drag in, or pick a file; drag a corner to resize; never wider than the panel
- **Links:** `Ctrl+K`, automatic for typed URLs, `Ctrl+click` to open, hover card to edit or remove
- **Input:** toolbar, `/` menu, Markdown shortcuts (`# `, `- `, `[] `, `**bold**`), standard keys
- **Kept from the notepad:** tabs with reorder and rename, find, autosave, font settings, expand, large-file warning

**Later:** search across all notes, pinned notes, pop-out window, code colouring, PDF/HTML export, bar button.

## Risks

| Risk | Response |
|---|---|
| A crash in the C++ code takes down the whole shell | Keep the module small; check every pointer and position; run tests with address sanitiser; test in a separate Quickshell process before the live shell |
| Saving loses content | Round-trip tests come before UI work; keep the previous version of a note on each session's first save |
| `DSlideout` is internal to DMS and may change | Thin wrapper; `requires_dms` in `plugin.json`; the old notepad remains as a fallback |
| Rebuilt `.so` is not picked up by plugin reload | Restart the shell after native changes; QML changes can still reload |
| Notes from elsewhere load remote images | Local images only; remote ones show a placeholder |
