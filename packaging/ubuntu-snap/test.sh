#!/bin/bash
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
snapfile=$(realpath "$1")
t=$(mktemp -d /tmp/hl-ime-snap-test.XXXXXX)
trap 'rm -rf -- "$t"' EXIT
unsquashfs -quiet -d "$t/extracted" "$snapfile"
p="$t/extracted"
cd "$p"
sha256sum --quiet -c meta/compact-lock.sha256
snap pack --check-skeleton "$p"
HL_IBUS_DIR="$p/ibus" /usr/bin/python3 -B "$repo/outputs/hl-ime/tests/test_ibus_policy.py"
HL_IBUS_DIR="$p/ibus" /usr/bin/python3 -B "$repo/outputs/hl-ime/tests/test_personalization.py"
env -i PATH=/usr/bin:/bin HOME="$t" "$p/bin/decode" --verify --top 3 nihk | tee "$t/decode.log"
grep -q '你好' "$t/decode.log"
mkdir -m 0700 "$t/components" "$t/home"
# Keep all application IDs, engine names and descriptions unchanged.
sed "s|/snap/bin/hl-ime.engine|$p/bin/engine|" "$p/meta/hl-ime.xml" > "$t/components/hl-ime-snap.xml"
test -x "$p/meta/hooks/install" && test -x "$p/meta/hooks/remove"
# Run the same IBus integration test as the source; reuse the registered-engine
# mode so the daemon discovers the component and starts the engine on demand.
env -i PATH=/usr/bin:/bin HOME="$t/home" XDG_CONFIG_HOME="$t/home/config" \
    XDG_DATA_HOME="$t/home/data" XDG_CACHE_HOME="$t/home/cache" \
    XDG_RUNTIME_DIR="$t/home" IBUS_ADDRESS="unix:path=$t/home/hltest.sock" \
    IBUS_COMPONENT_PATH="$t/components" LANG=C.UTF-8 GIO_USE_VFS=local \
    GSETTINGS_BACKEND=memory HL_ISOLATED_TEST=yes DISPLAY=:9987 PYTHONDONTWRITEBYTECODE=1 HL_IBUS_DIR="$p/ibus" \
    HL_LEARN=0 dbus-run-session -- bash -c '
        set -euo pipefail
        ibus-daemon -s -p disable -c disable -E disable -t none -a "$IBUS_ADDRESS" &
        pid=$!
        trap "kill $pid 2>/dev/null || true; wait $pid || true" EXIT
        for ((n=0;n<150;n++)); do
            [ ! -S "$HOME/hltest.sock" ] || break; sleep .02
        done
        /usr/bin/python3 "$1" --registered
    ' smoke "$repo/outputs/hl-ime/tests/ibus_smoke.py"
