"""Local MSPY library binding and opt-in persistent vocabulary. No network I/O."""
from __future__ import annotations

import ctypes as ct
import logging
import math
import os
from pathlib import Path
import re
import sqlite3
import time
from typing import NamedTuple

ROOT = Path(__file__).resolve().parents[1]
HAN = re.compile(r'[〇㐀-䶿一-鿿\U00020000-\U000323af]{1,12}')
SUFFIX = re.compile(r'[〇㐀-䶿一-鿿\U00020000-\U000323af]+$')
CODE = re.compile('[a-z;]{1,24}')


def data_dir():
    return Path(os.environ.get('XDG_DATA_HOME') or Path.home()/'.local/share')/'hl-ime'


def context_tail(text):
    m = SUFFIX.search(text[-24:])
    return m[0] if m else ''


class Choice(NamedTuple):
    text: str
    used: int
    kind: int = 0


class Native:
    """One handle per sequential event loop, shared by its input contexts."""
    def __init__(self, model=None, flags=0):
        model = Path(model or os.environ.get('HL_MODEL_DIR') or ROOT/'model')
        lib = ct.CDLL(str(ROOT/'libhlime.so'))
        ptr, string, integer = ct.c_void_p, ct.c_char_p, ct.c_int
        for name, params, ret in [
            ('create', [string]*5+[integer], ptr), ('destroy',[ptr],None),
            ('query',[ptr,string,string,integer,integer],string), ('error', [],string),
            ('boost',[ptr,string,string,ct.c_float],integer), ('reset',[ptr],None),
            ('normalize',[ptr,string],string),
        ]:
            f = getattr(lib, 'hl_'+name)
            f.argtypes, f.restype = params,ret
        self.lib = lib

        def path(filename):
            p = model/filename
            return bytes(p) if p.is_file() else b''
        self.h = lib.hl_create(bytes(model/'base.hlm'), path('skip.hla'),
                               path('long.hlr'), path('short.hlr'), path('class.hlc'), flags)
        if not self.h:
            raise RuntimeError(self.lib.hl_error().decode())
        self.cache = {}

    def close(self):
        if self.h:
            self.lib.hl_destroy(self.h)
            self.h = None

    def reset(self):
        self.lib.hl_reset(self.h)

    def normalized(self, keys):
        if not keys or not re.fullmatch('[a-z;]{1,128}',keys):
            return None
        value = self.lib.hl_normalize(self.h, keys.encode())
        return value.decode() if value else None

    def boost(self, keys, word, amount):
        return self.lib.hl_boost(self.h,keys.encode(),word.encode(),amount)

    def query(self, keys, left='', limit=36, ui=True):
        if not re.fullmatch('[a-z;]{1,128}',keys):
            return [],''
        raw = self.lib.hl_query(self.h,keys.encode(),context_tail(left).encode(),
                                max(1,min(limit,2048)),int(ui))
        if raw is None:
            raise RuntimeError(self.lib.hl_error().decode())
        hint, *lines = raw.decode().splitlines()
        items = []
        for line in lines:
            used,kind,text=line.split('\t')
            items.append(Choice(text,int(used),int(kind)))
        return items,hint


class UserWords:
    """Only explicit selections and locally supplied phrases. Store no left context."""
    def __init__(self, native, folder=None, enabled=True):
        self.native=native
        self.path=Path(folder or data_dir())/'words.sqlite3'
        self.enabled=enabled
        self.conn=None
        self.words={}
        if enabled and self.path.is_file():
            try:
                self._open()
                self.reload()
            except (sqlite3.Error,OSError):
                self._disable()

    def _disable(self):
        logging.warning('HL-IME 个人词库不可用，继续使用系统词库。')
        self.enabled=False
        self.close()

    def close(self):
        if self.conn is not None:
            self.conn.close()
            self.conn=None

    def _open(self):
        if self.conn is not None:
            return
        self.path.parent.mkdir(mode=0o700,parents=True,exist_ok=True)
        if self.path.is_symlink():
            raise OSError('will not follow a symlink to a personal database')
        fd=os.open(self.path,os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW,0o600)
        os.fchmod(fd,0o600)
        os.close(fd)
        self.conn=sqlite3.connect(self.path,timeout=.10)
        self.conn.execute('PRAGMA secure_delete=ON')
        self.conn.execute('CREATE TABLE IF NOT EXISTS words('
                          'code TEXT NOT NULL, word TEXT NOT NULL, times INTEGER NOT NULL,'
                          'updated INTEGER NOT NULL, PRIMARY KEY(code,word))')

    @staticmethod
    def valid(code, word):
        return bool(CODE.fullmatch(code) and HAN.fullmatch(word))

    def reload(self):
        self.words.clear()
        if self.conn:
            for code,word,n in self.conn.execute(
                    'SELECT code,word,times FROM words ORDER BY updated DESC LIMIT 4096'):
                if self.valid(code,word):
                    self.words.setdefault(code,[]).append((word,max(0,min(n,10000))))
            for rows in self.words.values():
                # Stable sort: recency breaks equal-count ties only.
                rows.sort(key=lambda item:-item[1])

    @staticmethod
    def bonus(count):
        # With one or two selections, even rank 2 cannot overtake model rank 1.
        return min(3.,.6*math.log1p(count))

    def remember(self, code, word):
        if not self.enabled or not self.valid(code,word):
            return False
        code = self.native.normalized(code) or code
        try:
            self._open()
            with self.conn:
                self.conn.execute('INSERT INTO words VALUES (?,?,1,?) '
                                  'ON CONFLICT(code,word) DO UPDATE SET '
                                  'times=min(times+1,10000),updated=excluded.updated',
                                  (code,word,time.time_ns()))
                self.conn.execute('DELETE FROM words WHERE rowid IN (SELECT rowid FROM words '
                                  'ORDER BY updated DESC LIMIT -1 OFFSET 4096)')
            self.reload()
            return True
        except (sqlite3.Error,OSError):
            self._disable()
            return False

    def forget(self, code, word):
        if not self.enabled or not self.conn:
            return False
        try:
            with self.conn:
                cur=self.conn.execute('DELETE FROM words WHERE code=? AND word=?',
                                      (self.native.normalized(code) or code,word))
            self.reload()
            return bool(cur.rowcount)
        except (sqlite3.Error,OSError):
            self._disable()
            return False

    def clear(self):
        if self.conn:
            with self.conn:
                self.conn.execute('DELETE FROM words')
            self.reload()

    def query(self, code, left='',limit=36):
        normalized=(self.native.normalized(code) or code) if self.words else code
        chosen=self.words.get(normalized,[])
        # Probe at least the normal UI candidate depth when personal entries
        # are present, so ordinary model candidates are not mistaken for new words.
        items,hint=self.native.query(code,left,max(45,limit) if chosen else limit)
        if chosen:
            counts=dict(chosen)
            scored=[]
            seen=set()
            for rank,item in enumerate(items,1):
                n=counts.get(item.text,0) if item.used==len(code) else 0
                if n:
                    seen.add(item.text)
                    item=Choice(item.text,item.used,5)
                scored.append((math.log(rank)-self.bonus(n),item))
            # The user may create words beyond the system lexicon. Give the
            # five most selected missing words a bounded rank-5 prior.
            for word,n in [(word,n) for word,n in chosen if n and word not in seen][:5]:
                scored.append((math.log(5)-self.bonus(n),Choice(word,len(code),5)))
            scored.sort(key=lambda pair:pair[0])
            items=[item for _,item in scored]
            if items and not hint.startswith(items[0].text):
                hint=''
        # Custom words at the beginning of longer compositions remain
        # visible below the first five model candidates, most selected first.
        for i in range(min(24,len(code)-1)//2*2,1,-2):
            if not self.words:
                break
            key=self.native.normalized(code[:i]) or code[:i]
            if key in self.words:
                w=self.words[key][0][0]
                if not any(c.used==i and c.text==w for c in items):
                    items.insert(min(len(items),5),Choice(w,i,5))
                break
        return items[:limit],hint
