"""Turn the upstream dictionaries into deterministic, portable MSPY training rows."""
import argparse
from collections import Counter
from functools import lru_cache
from pathlib import Path
import re
import sys
from mspy_codec import encode_syllable_mspy

han = re.compile('[〇㐀-䶿一-鿿\U00020000-\U000323af]{1,12}')
key = lru_cache(maxsize=None)(encode_syllable_mspy)


def entries(path):
    with path.open(encoding='utf-8') as f:
        for row in f:
            if row.strip() == '...':
                break
        for line in f:
            if line.startswith('#'):
                continue
            parts = line.strip().split('\t')
            if len(parts) >= 2 and han.fullmatch(parts[0]):
                yield parts


def make(raw, out, small):
    best = {}
    stats = Counter()
    tags = {}
    for row in (raw/'jieba_big.txt').read_text(encoding='utf-8').splitlines():
        parts = row.split()
        if len(parts) != 3:
            continue
        w, _, pos = parts
        bit = {'n':1, 'v':2, 'a':4, 'd':8, 'r':16, 'm':32, 'q':64, 'u':128}.get(pos[0],0)
        if bit:
            tags[w] = tags.get(w, 0) | bit
    sources = ['8105','base','others']
    if not small:
        sources += ['ext','tencent','41448']
    with out.open('w', encoding='utf-8') as dst:
        for tier, source in enumerate(sources):
            for parts in entries(raw/(source+'.dict.yaml')):
                w, syl = parts[:2]
                if small and (len(w)>8 or not all('一'<=ch<='鿿' for ch in w)):
                    continue
                freq = max(1, int(parts[2])) if len(parts)>2 and parts[2].isdigit() else 10
                if source == 'tencent':
                    if any(ch not in best for ch in w):
                        continue
                    freq = 10
                    code = ''.join(best[ch][1] for ch in w)
                else:
                    if len(syl.split()) != len(w):
                        continue
                    try:
                        code = ''.join(key(x.replace('ü','v')) for x in syl.split())
                    except KeyError:
                        stats['unencodable'] += 1
                        continue
                if source == '8105' and (w not in best or best[w][0]<freq):
                    best[w] = freq, code
                print(w, code, freq, tier, tags.get(w,0), sep='\t', file=dst)
                stats[source] += 1
        if not small:
            for line in Path(__file__).with_name('addon.tsv').read_text(encoding='utf-8').splitlines():
                if not line or line.startswith('#'):
                    continue
                w, syllables, freq = line.split('\t')
                assert han.fullmatch(w) and len(w)==len(syllables.split())
                code = ''.join(key(s) for s in syllables.split())
                print(w, code, freq, 1, tags.get(w, 1), sep='\t', file=dst)
                stats['addon'] += 1
    print(stats)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('raw', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--small', action='store_true', help='only v2 dictionary sources')
    args = p.parse_args()
    make(args.raw, args.output, args.small)
