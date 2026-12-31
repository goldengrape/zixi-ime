#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ "${1:-}" != --inside ]]; then
    exec /usr/bin/python3 - "$@" <<'PY'
import os, tempfile, subprocess, sys
with tempfile.TemporaryDirectory(prefix='hl-isolated-',dir='/tmp') as tmp:
    env=dict(HOME=tmp,XDG_CONFIG_HOME=tmp+'/config',XDG_DATA_HOME=tmp+'/data',
             XDG_CACHE_HOME=tmp+'/cache',XDG_RUNTIME_DIR=tmp,PATH='/usr/bin:/bin',
             IBUS_ADDRESS='unix:path='+tmp+'/hltest.sock',LANG='C.UTF-8',GIO_USE_VFS='local',
             GSETTINGS_BACKEND='memory',HL_ISOLATED_TEST='yes',DISPLAY=':9987',
             PYTHONDONTWRITEBYTECODE='1')
    if os.environ.get('HL_MODEL_DIR'):
        env['HL_MODEL_DIR']=os.path.abspath(os.environ['HL_MODEL_DIR'])
    raise SystemExit(subprocess.call(['dbus-run-session','--','bash',
        'tests/ibus-smoke.sh','--inside',*sys.argv[1:]],env=env))
PY
fi
[[ "$HL_ISOLATED_TEST" == yes && "$IBUS_ADDRESS" == "unix:path=$HOME/hltest.sock" ]]
shift
if [[ "${1:-}" == --registered ]]; then
    ./install.sh
fi
ibus-daemon -s -p disable -c disable -E disable -t none -a "$IBUS_ADDRESS" &
pid=$!
trap 'kill "$pid" 2>/dev/null || true; wait "$pid" || true' EXIT
for ((n=0; n<150; n++)); do
    if [[ -S "$HOME/hltest.sock" ]]; then break; fi
    sleep .02
done
/usr/bin/python3 tests/ibus_smoke.py "$@"
