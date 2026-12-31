#!/bin/bash
# Install nothing. Test the package from an isolated D-Bus/session data root.
set -euo pipefail
[ "$#" == 1 ] || { echo "Usage: $0 PACKAGE.deb" >&2; exit 2; }
pkg=$(realpath "$1")
scripts=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work"/{config/fcitx5,runtime,home}
chmod 0700 "$work/runtime"
dpkg-deb -x "$pkg" "$work/root"
export HL_MODEL_DIR="$work/root/usr/share/hl-ime-fcitx5/model"
(cd "$work/root/usr/share/hl-ime-fcitx5"; sha256sum --quiet -c "$work/root/usr/share/doc/hl-ime-fcitx5/model.sha256")
# FCITX_TEST_SYSROOT is an optional directory of extracted official packages.
# Without it, use the system daemon/runtime. Always isolate user configuration.
sys=${FCITX_TEST_SYSROOT:-}
multiarch=x86_64-linux-gnu
export HOME="$work/home" XDG_RUNTIME_DIR="$work/runtime" XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data"
export XDG_DATA_DIRS="$work/root/usr/share:${sys}/usr/share:/usr/share"
export FCITX_ADDON_DIRS="$work/root/usr/lib/$multiarch/fcitx5:${sys}/usr/lib/$multiarch/fcitx5"
if [ -n "$sys" ]; then export LD_LIBRARY_PATH="$sys/usr/lib/$multiarch"; fi
unset DISPLAY WAYLAND_DISPLAY FCITX_CONFIG_HOME FCITX_CONFIG_DIRS FCITX_DATA_HOME FCITX_DATA_DIRS
cat >"$work/config/fcitx5/profile" <<'PROFILE'
[Groups/0]
Name=Default
Default Layout=us
DefaultIM=hl-mspy

[Groups/0/Items/0]
Name=keyboard-us
Layout=

[Groups/0/Items/1]
Name=hl-mspy
Layout=

[GroupOrder]
0=Default
PROFILE
# Recreate the reported 2/2 conflict in a disposable DB only.
mkdir -p "$XDG_DATA_HOME/hl-ime"
/usr/bin/python3 - <<'PYFIX'
import os,sqlite3
from pathlib import Path
p=Path(os.environ['XDG_DATA_HOME'])/'hl-ime'/'words.sqlite3'
with sqlite3.connect(p) as c:
    c.execute('CREATE TABLE words(code TEXT NOT NULL,word TEXT NOT NULL,times INTEGER NOT NULL,updated INTEGER NOT NULL,PRIMARY KEY(code,word))')
    c.executemany('INSERT INTO words VALUES (?,?,?,?)',[('bhwo','帮我',2,1),('bhwo','棒我',2,2)])
PYFIX
dbus-run-session -- bash -c '
set -e
"$1" --disable=all --enable=dbus,dbusfrontend,keyboard,hlmspy -D >"$XDG_RUNTIME_DIR/fcitx.log" 2>&1 &
pid=$!
trap "kill $pid 2>/dev/null || true; wait $pid 2>/dev/null || true" EXIT
for i in {1..60}; do busctl --user status org.fcitx.Fcitx5 >/dev/null 2>&1 && break; sleep .05; done
if ! /usr/bin/python3 "$2"; then cat "$XDG_RUNTIME_DIR/fcitx.log" >&2; exit 1; fi
wait "$pid"
trap - EXIT
grep -F "Loaded addon hlmspy" "$XDG_RUNTIME_DIR/fcitx.log"
' bash "${sys}/usr/bin/fcitx5" "$scripts/smoke.py"
