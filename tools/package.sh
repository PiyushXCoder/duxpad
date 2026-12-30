#!/bin/sh
# Puts the ready-to-use plugin together.
#   tools/package.sh <libduxpadnative.so> <md4c source folder> <new folder>
set -eu
src=$(cd "$(dirname "$0")/.." && pwd)
lib=$1 md4c=$2 out=$3
[ ! -e "$out" ] || { echo "$out already exists" >&2; exit 1; }
mkdir -p "$out/core" "$out/ui" "$out/native"
cp "$src/plugin.json" "$src"/*.qml "$src/LICENSE" "$out/"
cp "$src"/core/*.qml "$out/core/"
cp "$src"/ui/*.qml "$out/ui/"
cp "$src/native/qmldir" "$out/native/"
cp "$lib" "$out/native/libduxpadnative.so"
cp "$md4c/LICENSE.md" "$out/LICENSE.md4c"
chmod 755 "$out/native/libduxpadnative.so"
cat > "$out/README.md" <<'R'
# Duxpad, ready to use

Made by the release workflow; don't edit. The source and instructions are at https://github.com/PiyushXCoder/duxpad
R
