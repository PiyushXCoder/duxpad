# Duxpad: plan

A WYSIWYG replacement for the DMS notepad. Same right-hand slide panel, same `Mod+Shift+N`, but with formatting, images, checkboxes, tables and links.

- [design.md](design.md): architecture, editor engine, storage, features
- [milestones.md](milestones.md): build order, with a "done when" for each step

## Decisions

| Topic | Decision | Why |
|---|---|---|
| Packaging | DMS plugin, type `daemon`, id `duxpad` | DMS unpacks its UI from its binary into `/run/user/…`, so patching the built-in notepad would not last. Plugins are the supported route. |
| Panel | Reuse DMS's own `DSlideout` | It is what the current notepad uses: slide animation, blur, expand button, edge gap, theme. |
| UI stack | QML / Qt Quick on Quickshell, with DMS widgets and theme | Same as the current notepad. |
| Editor | One Qt `TextEdit` showing a rich document | Native text selection, undo and input methods. No browser engine in the shell. |
| Extra code | Small C++ QML module, `Duxpad.Native` | The current notepad is pure QML, but QML alone cannot edit tables, resize images or save Markdown safely. |
| File format | Markdown files plus an `assets/` folder | Readable without Duxpad, easy to sync, search and back up. |

Rejected:

- **Web editor (TipTap etc. in QtWebEngine):** richest features, but puts Chromium inside the desktop shell and departs from the current stack.
- **Block editor (one text box per paragraph, like Notion):** pure QML, but selecting, copying and undoing across blocks must all be rebuilt by hand.

## What was tested (2026-12-30, DMS 2.2.1, Qt 6.12.1, offscreen)

Works:

- A C++ module in a plain folder loads in DMS's runtime by relative import. No root or environment variables needed.
- It can insert and edit tables in a live `TextEdit`.
- Headings, bold, links, checkboxes, tables and images render. Clicking a checkbox toggles it, and undo reverts it.
- Enter in a checklist starts a new checkbox.

Does not work out of the box, so the plan covers it:

| Found | Handled by |
|---|---|
| Saving `a\|b` in a table cell drops the escape and **corrupts the table** | Own Markdown writer |
| Text colour is lost on save; extra blank lines collapse; single line breaks merge | Own reader and writer |
| Enter after a heading makes another heading | Key handling |
| Enter in a table cell splits the row's Markdown; Tab inserts a tab | Key handling |
| Typing `**` is saved as literal asterisks | Markdown shortcuts |
| Links are dark blue on dark; quotes and code have no styling | Theme styling |

Later tested in a private niri session with the DMS runtime: panel and keyboard focus, image paste from the Wayland clipboard, drag and drop, and typing in a 5,000-line note. All work. Two Qt faults needed a workaround in `src/controller.cpp`: a crash after some undos, and slow painting of long rich text.

## Defaults chosen (say if you want otherwise)

1. Notes live in `~/.local/share/duxpad/`.
2. Existing notepad tabs are **copied** in; the originals are left alone.
3. The old notepad stays installed. Only the shortcut moves, so going back is a one-line change.
4. No sync, encryption or collaboration in v1.
