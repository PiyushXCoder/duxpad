#!/bin/sh
# Builds Duxpad and copies it into the DMS plugin folder.
#   ./install.sh              build and install
#   ./install.sh uninstall    remove the plugin (notes are kept)
# DUXPAD_DEST and DUXPAD_BUILD override the two folders.
set -eu
src=$(cd "$(dirname "$0")" && pwd)
dest=${DUXPAD_DEST:-${XDG_CONFIG_HOME:-$HOME/.config}/DankMaterialShell/plugins/duxpad}
build=${DUXPAD_BUILD:-$src/build}

if [ "${1:-}" = uninstall ]; then
    if [ ! -e "$dest" ]; then
        echo "Duxpad is not installed in $dest"
        exit 0
    fi
    grep -q '"id": "duxpad"' "$dest/plugin.json" || { echo "$dest does not look like Duxpad; nothing removed" >&2; exit 1; }
    rm -r "$dest"
    echo "Removed $dest. Your notes are still in ${XDG_DATA_HOME:-$HOME/.local/share}/duxpad"
    exit 0
fi

cmake -S "$src" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DDUXPAD_TESTS=OFF >/dev/null
cmake --build "$build"

mkdir -p "$dest/core" "$dest/ui" "$dest/native"
# Each file is swapped in whole: the shell may have the old library loaded.
put() {
    cp "$1" "$2.new"
    mv -f "$2.new" "$2"
}
had=no; [ -e "$dest/native/libduxpadnative.so" ] && had=yes
old=$(cat "$dest/native/libduxpadnative.so" 2>/dev/null | cksum)
for f in native/qmldir native/libduxpadnative.so; do
    put "$build/stage/$f" "$dest/$f"
done
for f in $(cd "$src" && echo core/*.qml ui/*.qml) DuxpadDaemon.qml DuxpadSettings.qml StartupCheck.qml plugin.json; do
    (cd "$src" && put "$f" "$dest/$f")
done
new=$(cat "$dest/native/libduxpadnative.so" | cksum)

echo "Installed in $dest"
if [ "$had" = yes ] && [ "$old" != "$new" ]; then
    echo "The native part changed: restart DMS to load it (dms restart)."
fi
