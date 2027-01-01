#!/bin/sh
# Runs tests that were built elsewhere against this system's Qt: tools/test-built.sh <build folder>
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
build=$1
export QT_QPA_PLATFORM=offscreen LANG=C.UTF-8 XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-$(mktemp -d)}"
for r in /usr/lib/qt6/bin/qmltestrunner /usr/lib64/qt6/bin/qmltestrunner; do
    [ ! -x "$r" ] || export QMLTESTRUNNER="$r"
done
"$build/tst_markdown"
"$build/tst_editor"
"$build/tst_drive"
sh "$here/tests/store.sh" "$build/stage/tst_store.qml"
