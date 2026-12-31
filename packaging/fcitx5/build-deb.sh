#!/bin/bash
set -euo pipefail
if [ "$#" -lt 2 ]; then echo "Usage: $0 LOCKED_COMPACT_DIST OUTPUT_DIR" >&2; exit 2; fi
pkg=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$pkg/../.." && pwd)
dist=$(realpath "$1")
out=$(realpath -m "$2")
shift 2
mkdir -p "$out"
[ "$(dpkg --print-architecture)" = amd64 ] || { echo "Build on amd64." >&2; exit 2; }
multiarch=$(gcc -print-multiarch)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
stage="$work/root"
version=0.3.0+compact.2
name="hl-ime-fcitx5_${version}_amd64.deb"
test ! -e "$out/$name"
mkdir -p "$stage"/{DEBIAN,usr/share/doc/hl-ime-fcitx5}
# Fcitx5 shares the exact previously evaluated Compact weights. No extra assets.
cd "$dist"
grep -E '  \./model/' "$repo/experiments/compact/lock.sha256" > "$work/model.sha256"
test "$(wc -l < "$work/model.sha256")" -eq 5
sha256sum --quiet -c "$work/model.sha256"
while read -r digest f; do
    test -f "$f" && test ! -L "$f"
    install -D -m 0644 "$f" "$stage/usr/share/hl-ime-fcitx5/$f"
done <"$work/model.sha256"
# Optional SDK paths for a no-sudo staged build; normal builds need no overrides.
cmake -S "$pkg" -B "$work/build" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR="lib/$multiarch" \
    -DCMAKE_SKIP_RPATH=ON "$@"
cmake --build "$work/build" --parallel 3
DESTDIR="$stage" cmake --install "$work/build"
cp "$work/model.sha256" "$stage/usr/share/doc/hl-ime-fcitx5/model.sha256"
install -m0644 "$pkg/README.md" "$stage/usr/share/doc/hl-ime-fcitx5/README.md"
install -m0644 "$repo/outputs/hl-ime/licenses/"* "$stage/usr/share/doc/hl-ime-fcitx5/"
cat > "$stage/DEBIAN/control" <<EOF2
Package: hl-ime-fcitx5
Version: $version
Section: utils
Priority: optional
Architecture: amd64
Maintainer: HL-IME
Installed-Size: $(du -sk "$stage" | cut -f1)
Depends: fcitx5 (>= 5.1.19), libfcitx5core7 (>= 5.1.19), libfcitx5utils2 (>= 5.1.19), libstdc++6 (>= 14), libgcc-s1, libc6 (>= 2.43), libglib2.0-0t64, libsqlite3-0 (>= 3.31.0), libzstd1
Description: HL-IME Microsoft Double Pinyin for Fcitx5
 Offline native Fcitx 5 input method with the HL-IME Compact model.
 Does not switch the input framework, restart the daemon or edit user settings.
EOF2
dpkg-deb --root-owner-group -Zxz --build "$stage" "$out/$name"
cd "$out"
sha256sum "$name" >"$name.sha256"
