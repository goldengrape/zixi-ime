import sys, subprocess
import numpy as np
from pathlib import Path
src=Path(sys.argv[1]).read_bytes()
assert src[:4]==b'HLA1'
x=np.frombuffer(src,'i1',offset=4+27653*2)
assert x.size==3*4096**2
for step in [8,12,16,24]:
    y=(np.rint(x.astype('f')/step)*step).clip(-128,127).astype('i1')
    blob=subprocess.check_output(['zstd','-6','-q','-c'],input=src[4:55310]+y.tobytes())
    Path(sys.argv[2],f'skip{step}.hla').write_bytes(b'HQAS'+blob)
    print(step,len(blob)+4,flush=True)
