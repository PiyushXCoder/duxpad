#!/bin/bash
# Drives the real panel with real DMS widgets, off-screen, in a throwaway home with no access to
# the running session. Needs DMS running once so its unpacked UI can be copied.
#   tests/ui/run.sh [folder for screenshots]
# ONLY=tabs,links runs just those parts; runs with different parts can go side by side.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/../.." && pwd)
dms=${DMS_TREE:-$(ls -dt "${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"/dms-shell/*/ 2>/dev/null | head -1)}
[ -f "$dms/DMSShell.qml" ] || { echo "No unpacked DMS UI found; set DMS_TREE" >&2; exit 2; }
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
shots=${1:-$t/shots}; mkdir -p "$shots" "$t/plugin" "$t/home/run"; chmod 700 "$t/home/run"

cp -r "$dms" "$t/tree"; chmod -R u+w "$t/tree"
# Off-screen there are no layer surfaces, so the file browser is a stand-in.
cat > "$t/tree/Modals/FileBrowser/FileBrowserSurfaceModal.qml" <<'Q'
import QtQuick
Item { property string browserTitle; property string bucket; property string mode; property bool multiple; property var filters; property string defaultName; signal accepted(var paths); signal dialogClosed; function open() {} }
Q
cat > "$t/tree/shell.qml" <<Q
//@ pragma UseQApplication
import QtQuick
import Quickshell
import qs.Common
import qs.Widgets
import qs.Services
import qs.Modals.FileBrowser
import qs.DCommon.Common as DC
ShellRoot {
    Component.onCompleted: {
        DC.Style.theme = Theme; DC.Style.settings = SettingsData; DC.I18n.backend = I18n; DC.Paths.backend = Paths; DC.Log.backend = Log;
        const c = Qt.createComponent("file://$t/plugin/Host.qml");
        if (c.status !== Component.Ready) { console.log("BAD", c.errorString()); console.log("DONE"); return; }
        c.createObject(this);
    }
}
Q
mkdir -p "${DUXPAD_BUILD:=$src/build}"
DUXPAD_DEST="$t/plugin/duxpad" DUXPAD_BUILD="$DUXPAD_BUILD" flock "$DUXPAD_BUILD" "$src/install.sh" >/dev/null
cp "$here"/*.qml "$here"/fixtures/* "$t/plugin/"

env -i PATH=/usr/local/bin:/usr/bin LANG=C.UTF-8 HOME="$t/home" XDG_CONFIG_HOME="$t/home/.config" XDG_STATE_HOME="$t/home/.state" \
    XDG_DATA_HOME="$t/home/.data" XDG_CACHE_HOME="$t/home/.cache" XDG_RUNTIME_DIR="$t/home/run" DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent \
    SHOT_DIR="$shots" ONLY="${ONLY:-}" QT_QPA_PLATFORM=offscreen QT_QUICK_CONTROLS_STYLE=Material QT_QUICK_BACKEND=software \
    timeout 90 qs -p "$t/tree" --no-color > "$t/log" 2>&1 &
pid=$!
while kill -0 $pid 2>/dev/null && ! grep -q DONE "$t/log"; do sleep 0.2; done
kill $pid 2>/dev/null || true
grep -aoE '(BAD|RESULT) .*' "$t/log" || { tail -30 "$t/log"; exit 1; }
grep -aq 'RESULT .* 0 failed' "$t/log"
