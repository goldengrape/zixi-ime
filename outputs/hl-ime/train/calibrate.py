"""Independent preference examples. No evaluation rows or personal history."""
import sys
from pathlib import Path
from math import log
import argparse
import random
import pyarrow.parquet as pq

from corpus import CLAUSE, JUNK, TRAD, BLACKLIST, LOW
sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'bench'))
from prepare import code, chat, dump, news


def heldout(path):
    file = pq.ParquetFile(path)
    for batch in file.iter_batches(columns=['text','language_score'], row_groups=list(range(32))):
        for doc, score in zip(batch.column(0).to_pylist(), batch.column(1).to_pylist()):
            if (score>=.96 and len(doc)<9000 and not JUNK.search(doc[:1400])
                and len(TRAD.findall(doc[:500])) < 3):
                for s in CLAUSE.findall(doc):
                    if not BLACKLIST.search(s) and not LOW.search(s):
                        yield s


def segment(s, costs):
    dp = [(0.,0)]
    for j in range(1,len(s)+1):
        choices = [(dp[j-1][0]+costs.get(s[j-1],18),j-1)]
        for i in range(max(0,j-6),j-1):
            cost = costs.get(s[i:j])
            if cost is not None:
                choices.append((dp[i][0]+cost,i))
        dp.append(min(choices))
    n = len(s)
    words = []
    while n:
        i = dp[n][1]
        words.append(s[i:n])
        n = i
    return words[::-1]


def main(raw, folder):
    rng = random.Random(837)
    exclude = set((folder/'exclude.txt').read_text().splitlines())
    costs = {}
    for line in (raw/'jieba_big.txt').open(encoding='utf-8'):
        fields = line.split()
        if len(fields)==3:
            costs[fields[0]] = log(7e7/int(fields[1]))
    available = []
    for stream,n in [(heldout(raw/'fw-00002.parquet'),64000),(chat(raw,'valid'),28500)]:
        pool = list(dict.fromkeys(s for s in stream if 5<=len(s)<=24 and s not in exclude))
        rng.shuffle(pool)
        available.extend(pool[:n])
        exclude.update(pool[:n])
    rng.shuffle(available)
    pairs = set()
    long_rows, short_rows = [], []
    for s in available:
        keys = code(s)
        if not keys: continue
        if len(long_rows)<41000:
            long_rows.append((keys,s))
            continue
        words = segment(s,costs)
        ids = list(range(1,len(words)))
        rng.shuffle(ids)
        for i in ids:
            w = words[i]
            left = ''.join(words[:i])
            if (not 2<=len(w)<=4 or len(left)<2 or left+w in exclude and left+w!=s
                or (left,w) in pairs):
                continue
            pairs.add((left,w))
            query = keys[2*len(left):2*(len(left)+len(w))]
            short_rows.append((query,w,left))
            if len(w)==2 and rng.random()<.65:
                short_rows.append((query,w,''))
            break
    # The development short-word set uses only MSR/PKU *training* sentences.
    dev=[]
    for words in news(raw,False):
        for i in range(1,len(words)):
            w=words[i]
            left=''.join(words[:i])[-20:]
            if 2<=len(w)<=4 and len(left)>=2 and left+w not in exclude and rng.random()<.009:
                k=code(left+w)
                if k: dev.append((k[-2*len(w):],w,left))
    rng.shuffle(dev)
    for name,rows in [('fit',long_rows),('fit_short',short_rows),('dev_short',dev[:6000])]:
        print(name,dump(folder/(name+'.tsv'),rows),flush=True)


if __name__ == '__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('raw',type=Path)
    p.add_argument('bench',type=Path)
    args=p.parse_args()
    main(args.raw,args.bench)
