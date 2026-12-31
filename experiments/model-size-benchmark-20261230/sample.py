from pathlib import Path
from hashlib import sha256
import random,sys,json
b,t=map(Path,sys.argv[1:]); hashes=[]
manifest=json.loads((b/'manifest.json').read_text())
for f in ('replay','short','short_bare'):
 p=b/(f+'.tsv'); assert sha256(p.read_bytes()).hexdigest()==manifest[f]['sha256'],f
for fn,n in [('replay.tsv',3000),('short.tsv',3000),('multigran/test_typos_sent.tsv',1000),('multigran/test_abbr_mixed.tsv',1000)]:
 p=b/fn; rows=p.read_bytes().splitlines(keepends=True); rng=random.Random('hl-ime-size-bench-20261230-'+fn); ids=sorted(rng.sample(range(len(rows)),n)); x=t/p.name; x.write_bytes(b''.join(rows[i] for i in ids)); hashes.append((x.name,n,sha256(x.read_bytes()).hexdigest(),sha256(p.read_bytes()).hexdigest()))
 if fn=='short.tsv':
  p2=b/'short_bare.tsv'; bare=p2.read_bytes().splitlines(keepends=True); assert len(rows)==len(bare)
  assert all(rows[i].rstrip(b'\r\n').split(b'\t')[:2]==bare[i].rstrip(b'\r\n').split(b'\t')[:2] for i in ids)
  y=t/p2.name; y.write_bytes(b''.join(bare[i] for i in ids));hashes.append((y.name,n,sha256(y.read_bytes()).hexdigest(),sha256(p2.read_bytes()).hexdigest()))
long=(t/'replay.tsv').read_bytes().splitlines(keepends=True)
ids=sorted(random.Random('hl-ime-size-bench-20261230-keystrokes').sample(range(len(long)),250))
p=t/'typing.tsv';p.write_bytes(b''.join(long[i] for i in ids));hashes.append((p.name,250,sha256(p.read_bytes()).hexdigest(),sha256((t/'replay.tsv').read_bytes()).hexdigest()))
(t/'sample-manifest.json').write_text(json.dumps(hashes,indent=2))
print([(x[0],x[1]) for x in hashes])
