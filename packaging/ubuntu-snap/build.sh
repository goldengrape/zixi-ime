#!/bin/bash
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$repo/packaging/ubuntu-snap"
if [ "$#" != 2 ]; then
    echo "Usage: $0 LOCKED_COMPACT_DIST OUTPUT_DIRECTORY" >&2; exit 2
fi
dist=$(realpath "$1")
out=$(realpath -m "$2")
mkdir -p "$out"
stage=$(mktemp -d /tmp/hl-ime-snap-build.XXXXXX)
chmod 0755 "$stage"
trap 'rm -rf -- "$stage"' EXIT
cd "$dist"
sha256sum --quiet -c "$repo/experiments/compact/lock.sha256"
while read -r hash f; do
    test -f "$f" && test ! -L "$f"
    # The lock file is trusted; only its exact entries are copied.
    install -D -m 0644 "$f" "$stage/$f"
done < "$repo/experiments/compact/lock.sha256"
chmod +x "$stage/hl_ime_cpp"
cp -R "$pkg/files/." "$stage"
mkdir -p "$stage/licenses"
cp "$repo/outputs/hl-ime/licenses/"* "$stage/licenses/"
# Keep the original Compact distribution immutable. Apply only this
# desktop frontend revision, then hash the exact installed file set.
install -m 0644 "$repo/outputs/hl-ime/ibus/core.py" "$stage/ibus/core.py"
install -m 0644 "$repo/outputs/hl-ime/ibus/engine.py" "$stage/ibus/engine.py"
install -m 0644 "$repo/outputs/hl-ime/ibus/composer.py" "$stage/ibus/composer.py"
install -m 0644 "$repo/outputs/hl-ime/ibus/settings.py" "$stage/ibus/settings.py"
(cd "$stage" && awk '{print $2}' "$repo/experiments/compact/lock.sha256" |
    xargs sha256sum > meta/compact-lock.sha256)
(cd "$stage" && sha256sum ibus/settings.py >> meta/compact-lock.sha256)
snap pack --check-skeleton "$stage"
name=hl-ime_0.3.0-compact.6_amd64.snap
test ! -e "$out/$name"
snap pack --filename="$name" --compression=xz "$stage" "$out"
cd "$out"
sha256sum "$name" > "$name.sha256"
wc -c "$name"
