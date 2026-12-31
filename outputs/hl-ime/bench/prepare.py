"""Generate and freeze MSPY development/eval cases independently of the decoder."""
from collections import Counter, defaultdict
from hashlib import sha256
from pathlib import Path
from zipfile import ZipFile
import argparse
import gzip
import json
import re
import sys
import tarfile

from pypinyin import lazy_pinyin

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'train'))
from mspy_codec import encode_syllables_mspy

HAN = re.compile(r'[一-鿿]+')
normalized = {'n': 'en', 'ng': 'en', 'm': 'mu', 'hng': 'heng', 'ê': 'e'}
SALT = 'ms-v3-blind-19'


def rank(text):
    return sha256((SALT + text).encode()).digest()


def code(text, syllables=None):
    seq = lazy_pinyin(text, errors='default') if syllables is None else syllables
    if len(seq) != len(text):
        return ''
    try:
        return encode_syllables_mspy([normalized.get(s, s).replace('ü', 'v') for s in seq])
    except KeyError:
        return ''


def news(raw, gold):
    with ZipFile(raw / 'icwb_fixed.zip') as z:
        for group in ('msr', 'pku'):
            name = f'gold/{group}_test_gold.utf8' if gold else f'training/{group}_training.utf8'
            with z.open(next(f for f in z.namelist() if f.endswith('/'+name))) as stream:
                for line in stream:
                    cur = []
                    for word in line.decode('utf-8-sig').split() + ['.']:
                        if HAN.fullmatch(word):
                            cur.append(word)
                        elif cur:
                            yield cur
                            cur = []


def baker(raw):
    lines = (raw/'baker.txt').read_text(encoding='utf-8-sig').splitlines()
    for header, pron in zip(lines[::2], lines[1::2]):
        # Only keep syllable-aligned Han clauses. No pypinyin fallback on this set.
        s = re.sub(r'#\d', '', header.split('\t', 1)[1])
        groups = HAN.findall(s)
        py = re.sub('[0-9]', '', pron).strip().split()
        if sum(map(len, groups)) != len(py):
            continue
        i = 0
        for text in groups:
            seq = py[i:i+len(text)]
            yield text, seq
            i += len(text)


def chat(raw, partition):
    with gzip.open(raw/f'lccc_{partition}.gz', 'rt') as f:
        for row in f:
            for turn in json.loads(row):
                yield from HAN.findall(turn.replace(' ', ''))


def weekly(raw, first, last):
    with tarfile.open(raw/'weekly.tar.gz', 'r:gz') as z:
        for member in z:
            m = re.search(r'/docs/issue-(\d+)\.md$', member.name)
            if not m or not first <= int(m.group(1)) <= last:
                continue
            for line in z.extractfile(member).read().decode().splitlines():
                if line.startswith(('!', '#', '    ', '~~~')):
                    continue
                yield from HAN.findall(line)


def dump(path, rows):
    with path.open('w', encoding='utf-8') as f:
        for r in rows:
            print(*r, sep='\t', file=f)
    return dict(n=len(rows), sha256=sha256(path.read_bytes()).hexdigest(),
                chars=sum(len(r[1]) for r in rows))


def main(raw, out):
    out.mkdir(exist_ok=True, parents=True)
    exclude = set()
    stats = {}
    long_sets = {}
    # Independent samples, ordered only by salted SHA256, not by difficulty or lexicon.
    def collect(name, stream, n, annotated=False, low=8, high=24):
        pool = {}
        for item in stream:
            s, seq = item if annotated else (item, None)
            if low <= len(s) <= high and s not in exclude:
                pool.setdefault(s, seq)
        rows = []
        for s in sorted(pool, key=rank):
            c = code(s, pool[s])
            if not c:
                continue
            rows.append((c, s))
            exclude.add(s)
            if len(rows) >= n:
                break
        if not rows:
            raise RuntimeError(name)
        stats[name] = dump(out/(name+'.tsv'), rows)
        print(name, len(pool), '->', len(rows), flush=True)
        long_sets[name] = rows

    collect('baker', baker(raw), 3000, True)
    collect('chat', chat(raw, 'test'), 3000)
    collect('tech', weekly(raw, 360, 425), 3000)
    collect('news', (''.join(w) for w in news(raw, True)), 3000)
    # Only gold boundaries. Neither a dictionary lookup nor a frequency threshold.
    pairs = {}
    for words in news(raw, True):
        for i in range(1, len(words)):
            w = words[i]
            left = ''.join(words[:i])[-20:]
            if 2 <= len(w) <= 4 and len(left) >= 2 and left+w not in exclude:
                pairs.setdefault((left, w), words[i-1])
    short, labels = [], defaultdict(set)
    for left, w in sorted(pairs, key=lambda p:rank('\t'.join(p))):
        whole = code(left+w)
        if not whole:
            continue
        c = whole[-2*len(w):]
        labels[c].add(w)
        short.append((c, w, left, pairs[left, w]))
        exclude.add(left+w)
        if len(short) >= 15000:
            break
    short = [r+(int(len(labels[r[0]]) > 1),) for r in short]
    stats['short'] = dump(out/'short.tsv', short)
    stats['short_bare'] = dump(out/'short_bare.tsv', [x[:2] for x in short])
    # Interleave the four domains so even a partial external replay remains balanced.
    replay = [row for bundle in zip(*(long_sets[k] for k in ('baker','chat','tech','news')))
              for row in bundle]
    stats['replay'] = dump(out/'replay.tsv', replay)
    stats['paired'] = dump(out/'paired.tsv', replay[:2400]+short[:3000]+[x[:2] for x in short[:3000]])
    stats['remaining'] = dump(out/'remaining.tsv', replay[2400:]+short[3000:]+[x[:2] for x in short[3000:]])
    # Dev used for iteration only. Distinct weekly issues and LCCC validation split.
    collect('dev_chat', chat(raw, 'valid'), 4000, low=5)
    collect('dev_tech', weekly(raw, 262, 359), 4000, low=5)
    collect('dev_news', (''.join(w) for w in news(raw, False)), 4000, low=5)
    dev = [r for rows in zip(long_sets['dev_chat'], long_sets['dev_tech'], long_sets['dev_news'])
           for r in rows]
    stats['dev'] = dump(out/'dev.tsv', dev)
    (out/'exclude.txt').write_text(''.join(s+'\n' for s in sorted(exclude)))
    (out/'manifest.json').write_text(json.dumps(stats, indent=2)+'\n')
    print('Contested',sum(x[4] for x in short),'exclusions',len(exclude))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('raw', type=Path)
    parser.add_argument('out', type=Path)
    args = parser.parse_args()
    main(args.raw, args.out)
