"""Create the inputs missing from hl_ime_cpp_v2.zip without changing its scoring."""
import argparse
import importlib.util
from itertools import islice
from pathlib import Path
import sys
from zipfile import ZipFile
import tempfile

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('v2', type=Path, help='extracted original source directory')
p.add_argument('raw', type=Path)
p.add_argument('corpus', type=Path)
p.add_argument('exclude', type=Path)
p.add_argument('out', type=Path)
a = p.parse_args()
names = ['zhihu_hotlist_2026-08-30.txt', 'public_articles_2026-11-19.txt',
         'public_articles_2026-11-23.txt', 'public_articles_2026-11-30.txt',
         'public_articles_2026-12-07.txt']
a.out.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(a.v2.resolve()))
import build_model as v2

with tempfile.TemporaryDirectory() as root:
    root = Path(root)
    # Adapt file layout only. Original model builder uses these five hardcoded paths.
    v2.RIME_DIR, v2.CORP_DIR = str(a.raw), str(root)
    v2.MODEL_PATH = str(a.out/'v2.bin')
    (root/'jieba_big.txt').symlink_to((a.raw/'jieba_big.txt').resolve())
    ban = set(a.exclude.read_text().splitlines())
    news = root/'icwb2-data/training'
    news.mkdir(parents=True)
    with ZipFile(a.raw/'icwb_fixed.zip') as z, (a.out/'small-news.txt').open('w') as small:
        for group in ['msr','pku']:
            name = group+'_training.utf8'
            src = root/name
            src.write_bytes(z.read(next(f for f in z.namelist() if f.endswith('/'+name))))
            with (news/name).open('w') as dst:
                for words in v2.read_sighan_segmented(src):
                    s = ''.join(words)
                    if s not in ban:
                        print(*words, file=dst)
                        print(s, file=small)
    # Original modern sources absent. 10,000 clean clauses each from two new sources,
    # weighted three times as in v2. Empty placeholders add no artificial evidence.
    for fn in names + ['sentencecoach.jsonl']:
        (root/fn).touch()
    with (root/names[0]).open('w') as f:
        for name in ['lccc_train-00.txt', 'fw-00000-00.txt']:
            with (a.corpus/name).open() as inp:
                f.writelines(islice(inp, 10000))
    (a.out/'small-modern.txt').write_bytes((root/names[0]).read_bytes())
    v2.main()
