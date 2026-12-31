#!/usr/bin/python3
"""Fcitx5 5.1+ real D-Bus input context acceptance; run only via test.sh."""
import os
from pathlib import Path
import sqlite3
from gi.repository import Gio, GLib

BUS = "org.fcitx.Fcitx5"
CONTROLLER = "org.fcitx.Fcitx.Controller1"
FRONTEND = "org.fcitx.Fcitx.InputContext1"
C = Gio.bus_get_sync(Gio.BusType.SESSION, None)
signals = []
ctx = GLib.MainContext.default()

def call(path, interface, name, sig=None, args=()):
    result = C.call_sync(BUS, path, interface, name, GLib.Variant(sig,args) if sig else None,
                         None, Gio.DBusCallFlags.NONE, 10000, None).unpack()
    while ctx.pending():
        ctx.iteration(False)
    return result

def controller(name, sig=None, args=()):
    return call("/controller", CONTROLLER, name, sig, args)

def f(name, sig=None, args=()):
    return call(path, FRONTEND, name, sig, args)

def key(k, mods=0, release=False):
    return f("ProcessKeyEvent", "(uuubu)", (ord(k) if isinstance(k,str) else k,0,mods,release,0))[0]

def enter(keys):
    for k in keys:
        assert key(k), (keys, k, signals[-4:])

def ui():
    return next(value for name,value in reversed(signals) if name=="UpdateClientSideUI")

def commits():
    return [value[0] for name,value in signals if name=="CommitString"]

path,_=call("/org/freedesktop/portal/inputmethod","org.fcitx.Fcitx.InputMethod1","CreateInputContext",
            "(a(ss))",([("program","hl-ime-isolated-test")],))
C.signal_subscribe(BUS,FRONTEND,None,path,None,Gio.DBusSignalFlags.NONE,
                   lambda _c,_sender,_p,_i,name,value,_data: signals.append((name,value.unpack())),None)
flags = (1<<39)|(1<<6)|(1<<4)|(1<<1) # Client panel, surrounding, formatted/plain preedit
f("SetCapability","(t)",(flags,))
f("FocusIn")
controller("SetCurrentIM","(s)",("hl-mspy",))
assert controller("CurrentInputMethod")==("hl-mspy",)
assert controller("AddonForIM","(s)",("hl-mspy",))==("hl-mspy",)

# No abbreviations; incomplete double-pinyin remains valid.
enter("n")
assert ui()[4] and len(ui()[4])==9
f("Reset")
for code, word in [("nihk","你好"),("bzj;","北京")]:
    enter(code)
    line = ui()
    assert line[6]==2 and len(line[4])==9 and line[4][0][1]==word, line # Horizontal
    assert key(" ") and commits()[-1]==word
    print(f"{code} => {word}, horizontal / 9")
f("Reset")
enter("bhwo")
assert ui()[4][0][1].startswith("帮我"),ui()[4]
assert key(" ") and commits()[-1]=="帮我"
db=Path(os.environ["XDG_DATA_HOME"])/"hl-ime"/"words.sqlite3"
assert sqlite3.connect(db).execute("SELECT times FROM words WHERE code='bhwo' AND word='帮我'").fetchone()==(2,)
print("2/2 conflict: 帮我 retained; ordinary first choice count unchanged")
f("Reset")
enter("wzrrudpnuurufa")
line=ui()
assert line[6]==1 and len(line[4])==9, line # Vertical
print("long list => vertical / 9")
assert key(0xff56) # PageDown
line=ui()
assert len(line[4]) and line[4][0][0].startswith("1"), line
assert key("1")
if ui()[4]:
    assert key(" ") # complete remaining prefix if needed
assert commits()[-1]
f("Reset")
print("PageDown + number => selection")

# Candidate click, explicit secondary selection learning, context privacy.
enter("nihk")
second=ui()[4][1][1]
f("SelectCandidate","(i)",(1,))
assert commits()[-1]==second
db=Path(os.environ["XDG_DATA_HOME"])/"hl-ime"/"words.sqlite3"
def recorded():
    return sqlite3.connect(db).execute("SELECT * FROM words").fetchall()
prior=recorded()
assert any(r[0]=="nihk" and r[1]==second for r in prior)
for secret in [1<<3,1<<36]:
    f("SetCapability","(t)",(flags|secret,))
    for k in "nihk ": assert not key(k)
    assert recorded()==prior
    assert commits()[-1]==second
    f("SetCapability","(t)",(flags,))
print("explicit learning, password and sensitive-field passthrough verified")
f("Reset")
enter("nihk")
assert ui()[4][0][1]=="你好",ui()[4]
assert any(v[1].startswith(second) for v in ui()[4]),ui()[4]
print("single secondary choice remains visible and does not displace model first")
assert key(0xff1b)
assert not ui()[4]
assert key(",") and commits()[-1]=="，"
f("FocusOut")
f("DestroyIC")
print("personal recall, Escape, punctuation and cleanup verified")
controller("Exit")
