"""Paired abbreviation flag comparison using released ABI and frozen inputs."""
import argparse
from collections import Counter
from hashlib import sha256
import json,math
from pathlib import Path
import sys,time

repo=Path(__file__).resolve().parents[2]
p=argparse.ArgumentParser(description=__doc__)
p.add_argument("package_root",type=Path)
p.add_argument("frozen",type=Path)
p.add_argument("result",type=Path)
a=p.parse_args()
sys.path.insert(0,str(a.package_root/"ibus"))
sys.path.insert(0,str(repo/"outputs/hl-ime/bench"))
from core import Native
from engine import engine_flags
from score_tsv import load_gold,summarize

assert engine_flags({})==2
assert not a.result.exists()
for l in (repo/"experiments/compact/lock.sha256").read_text().splitlines():
    expected,name=l.split()
    if name=="./ibus/engine.py":
        continue
    assert sha256((a.package_root/name).read_bytes()).hexdigest()==expected,name
manifest=json.loads((repo/"experiments/compact/sample-manifest.json").read_text())
samples={}
for name,n,digest,source in manifest:
    path=a.frozen/name
    assert sha256(path.read_bytes()).hexdigest()==digest,name
    samples[name]=load_gold(path)
    assert len(samples[name])==n,name
out={"protocol":"packaged C ABI, ui=1, top9, reset each full example, no personal learning",
     "sample_manifest_sha256":sha256((repo/"experiments/compact/sample-manifest.json").read_bytes()).hexdigest(),
     "configurations":{}}
for flags in (0,engine_flags({})):
    native=Native(model=a.package_root/"model",flags=flags)
    result={}
    try:
        for name,gold in samples.items():
            predictions=[]
            kinds=Counter()
            key_ms=[]
            for code,ref,left,_ in gold:
                native.reset()
                started=time.perf_counter()
                if name=="typing.tsv":
                    for length in range(1,len(code)+1):
                        tick=time.perf_counter()
                        items,_=native.query(code[:length],left,9,ui=True)
                        key_ms.append((time.perf_counter()-tick)*1000)
                        if flags==2: assert all(c.kind!=3 for c in items)
                else:
                    items,_=native.query(code,left,9,ui=True)
                elapsed=(time.perf_counter()-started)*1000
                if flags==2: assert all(c.kind!=3 for c in items)
                predictions.append((elapsed,[c.text for c in items]))
                kinds.update(c.kind for c in items)
            stats=summarize(name,gold,predictions)
            stats["candidate_kind_counts"]={str(k):v for k,v in sorted(kinds.items())}
            if key_ms:
                key_ms.sort();assert len(key_ms)==6146
                stats["keys"]=len(key_ms)
                stats["key_p50_ms"]=round(key_ms[math.ceil(.50*len(key_ms))-1],3)
                stats["key_p95_ms"]=round(key_ms[math.ceil(.95*len(key_ms))-1],3)
            result[name]=stats
            print("flags",flags,name,stats,flush=True)
    finally:
        native.close()
    out["configurations"][str(flags)]=result
a.result.write_text(json.dumps(out,indent=2)+"\n")
