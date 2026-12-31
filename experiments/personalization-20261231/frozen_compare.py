"""Compare every unchanged no-history candidate and hint against prior frontend."""
import sys,tempfile,json,hashlib,importlib.util
from pathlib import Path
old,new,frozen=map(Path,sys.argv[1:]);repo=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(new));sys.path.insert(0,str(repo/'outputs/hl-ime/bench'))
from core import Native,UserWords
from score_tsv import load_gold
spec=importlib.util.spec_from_file_location('old_core',old/'core.py');prev=importlib.util.module_from_spec(spec);spec.loader.exec_module(prev)
manifest=json.loads((repo/'experiments/compact/sample-manifest.json').read_text())
a=prev.Native(flags=2);b=Native(flags=2)
try:
    with tempfile.TemporaryDirectory() as root:
        x=prev.UserWords(a,root,False);y=UserWords(b,root,False)
        for name,n,digest,_ in manifest:
            path=frozen/name;assert hashlib.sha256(path.read_bytes()).hexdigest()==digest
            samples=load_gold(path);assert len(samples)==n;count=0
            for code,ref,left,_ in samples:
                a.reset();b.reset()
                for keys in ([code] if name!='typing.tsv' else [code[:i] for i in range(1,len(code)+1)]):
                    v=x.query(keys,left,9);w=y.query(keys,left,9);assert v==w,(name,count);count+=1
            print(name,n,'records',count,'queries; exact ordered Top9 + hints identical',flush=True)
finally:a.close();b.close()
