"""Reindex HLC1 word metadata, preserve bigrams, coarsen higher features."""
import sys, struct, subprocess
import numpy as np
from pathlib import Path
src,mask,step,dest=sys.argv[1:]
data=Path(src).read_bytes()
keep=np.load(mask)
step=int(step)
out=bytearray(data[:8])
pos=8
for size,limit in [(27653,8192),(len(keep),49152)]:
    assert struct.unpack_from('<II',data,pos)==(size,limit)
    pos+=8
    meta=np.frombuffer(data,'u4',size,pos)
    pos+=4*size
    if size==len(keep): meta=meta[keep]
    out.extend(struct.pack('<II',len(meta),limit))
    out.extend(meta.tobytes())
    out.extend(data[pos:pos+192**2])
    pos+=192**2
    x=np.frombuffer(data,'i1',192**3+2*limit*192,pos)
    pos+=len(x)
    out.extend((np.rint(x.astype('f')/step)*step).clip(-128,127).astype('i1').tobytes())
assert pos==len(data)
blob=subprocess.check_output(['zstd','-5','-q','-c'],input=out)
Path(dest).write_bytes(b'HQCL'+blob)
print(dest,len(blob)+4)
