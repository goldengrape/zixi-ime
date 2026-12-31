"""Libpinyin 2.10.3, Microsoft double pinyin, no user data. Sentence API only."""
from ctypes import CDLL, c_bool, c_char_p, c_int, c_size_t, c_uint8, c_void_p, POINTER, byref
from ctypes.util import find_library
import argparse
import time
from pathlib import Path
from tempfile import TemporaryDirectory


def evaluate(files, out, directory, user_dir):
    library=CDLL(find_library('pinyin') or 'libpinyin.so.15')
    def fn(name,ret,*args):
        f=getattr(library,'pinyin_'+name)
        f.argtypes=args
        f.restype=ret
        return f
    free=CDLL('libglib-2.0.so.0').g_free
    free.argtypes=[c_void_p]
    free.restype=None
    ctx=fn('init',c_void_p,c_char_p,c_char_p)(bytes(directory),user_dir.encode())
    if not ctx: raise RuntimeError('missing libpinyin data')
    if not fn('set_double_pinyin_scheme',c_bool,c_void_p,c_int)(ctx,2):
        raise RuntimeError('DOUBLE_PINYIN_MS failed')
    instance=fn('alloc_instance',c_void_p,c_void_p)(ctx)
    parse=fn('parse_more_double_pinyins',c_size_t,c_void_p,c_char_p)
    reset=fn('reset',c_bool,c_void_p)
    guess=fn('guess_sentence',c_bool,c_void_p)
    context=fn('guess_sentence_with_prefix',c_bool,c_void_p,c_char_p)
    sentence=fn('get_sentence',c_bool,c_void_p,c_uint8,POINTER(c_char_p))

    def query(code, left=b''):
        reset(instance)
        n=parse(instance,code)
        if n!=len(code): return ''
        success=context(instance,left) if left else guess(instance)
        text=c_char_p()
        if not success or not sentence(instance,0,byref(text)) or not text.value:
            return ''
        try: return text.value.decode()
        finally: free(text)

    examples=[query(k) for k in (b'nihk',b'vsgo',b'bzj;',b'wzrrudpn')]
    print('MSPY check',examples,flush=True)
    if examples[:2]!=['你好','中国']: raise RuntimeError('MSPY check failed')
    for path in files:
        n=hits=empty=0
        with path.open() as f,(out/(path.stem+'.lib.tsv')).open('w') as dest:
            for line in f:
                keys,ref,*tail=line.rstrip('\n').split('\t')
                start=time.perf_counter_ns()
                ans=query(keys.encode(),tail[0].encode() if tail else b'')
                ms=(time.perf_counter_ns()-start)*1e-6
                print(keys,ref,f'{ms:.6f}',ans,sep='\t',file=dest)
                n+=1
                empty+=not ans
                hits+=ans==ref
        print(path,n,hits,100*hits/n,empty,flush=True)
    fn('free_instance',None,c_void_p)(instance)
    fn('fini',None,c_void_p)(ctx)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('out',type=Path)
    p.add_argument('files',nargs='+',type=Path)
    p.add_argument('--data',type=Path,default=next(Path('/usr/lib').glob('*/libpinyin/data'),None))
    a=p.parse_args()
    a.out.mkdir(exist_ok=True,parents=True)
    with TemporaryDirectory() as u:
        evaluate(a.files,a.out,a.data,u)
