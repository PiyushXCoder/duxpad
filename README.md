<p align="center">
  <img src="docs/banner.png" alt="Duxpad: rich notes that slide in from the edge of your desktop, shown in light and dark">
</p>

# <img src="docs/logo.svg" width="32" alt=""> Duxpad

A rich text replacement for the DMS (Dux Modular Shell) notepad. It opens in the same slide panel, formats as you type, and saves plain Markdown files.

- **Everything in one note:** headings, checklists, tables, images, links, quotes, code, highlights and text color
- **Quick to write:** type `/` for a menu, or Markdown like `# ` and `[] `
- **Your files:** one `.md` file per note, saved by itself, with backups
- **Private:** notes stay on your computer unless you turn on backup to your own Google Drive. Nothing in a note is fetched from the web, and links never start programs
- **At home in DMS:** follows your theme, in light and dark

| Dark | Light | The `/` menu |
|:-:|:-:|:-:|
| <img src="docs/dark.png" width="270" alt="A note with a picture, checklist, table, quote and code, in the dark theme"> | <img src="docs/light.png" width="270" alt="The same note in the light theme"> | <img src="docs/slash.png" width="270" alt="The slash menu, listing blocks to insert"> |

## Install

### Arch Linux

Install [`duxpad-git`](https://aur.archlinux.org/packages/duxpad-git) from the AUR, for example with `yay`:

    yay -S duxpad-git

Then [turn it on](#turn-it-on). After an update, run `dms restart`.

### From source

Needs DMS 2.2 or newer, Qt 6.8 or newer (base and declarative, with headers), `md4c` 0.6 or newer, `cmake`, `ninja` and a C++ compiler. On Arch:

    sudo pacman -S --needed git qt6-base qt6-declarative md4c cmake ninja gcc

Then:

    git clone https://github.com/PiyushXCoder/duxpad.git
    cd duxpad
    ./install.sh

To update, run `git pull` and `./install.sh` again. If it says the native part changed, run `dms restart`; otherwise `dms ipc call plugins reload duxpad` is enough.

Use one method or the other. To switch to the AUR package, run `./install.sh uninstall`, install the package, then run `dms restart`. Your notes are kept.

### Turn it on

    dms ipc call plugin-scan scan
    dms ipc call plugins enable duxpad
    dms ipc call duxpad toggle

## Shortcut

In your niri config, point the notepad bind at Duxpad:

    Mod+Shift+N { spawn "dms" "ipc" "call" "duxpad" "toggle"; }

On other compositors, bind a key to `dms ipc call duxpad toggle`.

To go back to the built-in notepad, change `duxpad` to `notepad`. It is still installed.

## Uninstall

    dms ipc call plugins disable duxpad
    sudo pacman -R duxpad-git      # if you used the AUR
    ./install.sh uninstall         # if you installed from source

Your notes stay in `~/.local/share/duxpad`.

## Use

| Keys | Does |
|---|---|
| `/` | menu of blocks to insert |
| Ctrl+B, I, U | bold, italic, underline |
| Ctrl+E | code |
| Ctrl+Shift+S, H, C | strikethrough, highlight, text color |
| Ctrl+1, 2, 3, 0 | headings, plain text |
| Ctrl+Shift+7, 8, 9 | numbered, bulleted, checklist |
| Ctrl+K | add or edit a link; Ctrl+click opens one |
| Ctrl+V | paste text, formatted text, tables or images |
| Ctrl+Shift+V | paste as plain text |
| Ctrl+F | find |
| Ctrl+T, W, Tab | new, close, next tab |
| Ctrl+O, S | open a file, save now |
| Esc | close the menu, find bar or panel |

Typing `# `, `- `, `1. `, `[] `, `> `, ` ``` ` or `**bold**` formats as you go. Drag an image's corner to resize it, a tab to move it. Double-click a tab to rename it.

The "More" button has *Import from the old notepad* (it copies; the old notes are never changed) and *Remove unused images*. *Settings* in the same menu opens Duxpad's page in the DMS settings: fonts, text size, side, widths, opacity, gap, formatting buttons and autosave. Side, opacity and gap follow the built-in notepad until you change them.

Other commands: `dms ipc call duxpad open|close|toggle|expand|collapse|toggleExpand|newNote|openFile <absolute path>`.

## Google Drive backup

Optional, and off until you sign in: *More*, *Settings*, *Google Drive backup*. Duxpad can only see files it made in your Drive, never the rest. The [privacy policy](https://duxpad.piyushxcoder.in/privacy) has the details.

- It is a one-way copy, not a sync: changes made in Drive don't come back by themselves.
- Changed notes are sent about a minute after you stop typing, and at least every 10 minutes while you type. Each image is sent once.
- Each computer has its own folder, `Duxpad/<computer name>`. Notes you delete move to `Deleted` in it; Duxpad never erases anything in Drive.
- *Restore notes* brings back what is missing from any computer's backup. Nothing is overwritten: a note that differs comes back as a copy.
- Files opened from elsewhere are not backed up, and the copies in Drive are not encrypted by Duxpad.

The sign-in is kept in the system keyring (through `secret-tool`, from `libsecret`), or without one in a file only your user can read.

Releases include Duxpad's Google client. Google doesn't allow it in public source code, so if you build Duxpad yourself (the AUR package does too), backup needs your own: create an OAuth client of type *Desktop app*, turn on the Google Drive API, and set `DUXPAD_GOOGLE_CLIENT_ID` and `DUXPAD_GOOGLE_CLIENT_SECRET` in the environment when building, or in the shell's environment.

## Files

- `~/.local/share/duxpad/notes/*.md`: one file per note
- `~/.local/share/duxpad/assets/`: images
- `~/.local/share/duxpad/backup/`: each note as it was before its first edit since DMS started, plus `conflict-…` and `unsaved-…` copies of text that would otherwise be lost
- `~/.local/state/duxpad/session.json`: tabs, titles, cursor positions
- `~/.local/state/duxpad/drive.json`: what has been backed up to Google Drive

Closed notes go to the trash. A `.md` file opened from elsewhere is only written after you edit it, but saving then puts the whole file in Duxpad's Markdown style. Other files are edited as plain text.

Images from the web are never fetched; a placeholder is shown. SVG images are not drawn either, because a small one can freeze the shell. Links open only web pages, mail and existing files, never programs.

Known limits: unused link reference definitions are dropped on save, tables inside list items become ordinary tables, and an image in a table cell can stick out a little.

## Develop

    cmake -B build -G Ninja && cmake --build build
    ctest --test-dir build --output-on-failure
    tests/ui/run.sh            # the whole panel, off-screen; needs DMS running

`-DDUXPAD_SANITIZE=ON` builds with address and undefined-behaviour checks. `FUZZ_SECONDS` and `FUZZ_SEED` control the random tests. The design is in [plan/](plan/).

### Release

Set the new version in `plugin.json` and `CMakeLists.txt` and push. Then, on GitHub, open Actions, choose *Release* and *Run workflow*, type the version and untick *Trial*. It builds the native part on Debian 13, tests it on several distributions, fills `store/` (the ready-to-use plugin; never edit it by hand), tags that commit and publishes the release. A trial only builds and tests.

## License

[MIT](LICENSE). Prebuilt copies include [md4c](https://github.com/mity/md4c), also MIT.
