#!/bin/sh
# Runs the note store tests against a throwaway home, never the real notes.
T=$(mktemp -d) || exit 1
trap 'rm -rf "$T"' EXIT
export HOME="$T" XDG_DATA_HOME="$T/data" XDG_STATE_HOME="$T/state" XDG_CONFIG_HOME="$T/config" XDG_CACHE_HOME="$T/cache"
export QT_QPA_PLATFORM=offscreen
mkdir -p "$T/data" "$T/state/dms/notepad-files" "$T/out"
"${QMLTESTRUNNER:-/usr/lib/qt6/bin/qmltestrunner}" -input "$1"
