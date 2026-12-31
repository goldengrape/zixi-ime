#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/test
c++ -O2 -std=c++20 -shared -fPIC ../../outputs/hl-ime/src/{engine.cpp,api.cpp} -o build/test/libhl.so
python3 - <<'PY'
import ctypes as c
from pathlib import Path
L=c.CDLL('./build/test/libhl.so');p=c.c_char_p
L.hl_create.argtypes=[p,p,p,p,p,c.c_int];L.hl_create.restype=c.c_void_p
L.hl_query.argtypes=[c.c_void_p,p,p,c.c_int,c.c_int];L.hl_query.restype=p
L.hl_destroy.argtypes=[c.c_void_p]
h=L.hl_create(b'Resources/base.hlm',None,b'Resources/long.hlr',b'Resources/short.hlr',None,0);assert h
def query(key,ctx=''):
    a=L.hl_query(h,key.encode(),ctx.encode(),9,1).decode().splitlines()[1:]
    assert all(len(row.split('\t')) == 3 for row in a),a
    return [row.split('\t') for row in a]
assert query('nihk')[0][2]=='你好'
assert any('京' in w[2] for w in query('j;','北')),query('j;','北')
assert query('nihk')[0][0]=='4'
L.hl_destroy(h);print('shared engine: nihk→你好; j; after 北→candidate 京; returned consumption=4')
PY
