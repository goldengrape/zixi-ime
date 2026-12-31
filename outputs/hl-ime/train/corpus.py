"""Sanitize a reproducible text stream. Only the public training split is read."""
import argparse
from collections import Counter
from concurrent.futures import ProcessPoolExecutor
import gzip
import json
from pathlib import Path
import re
import sys

CLAUSE = re.compile(r'[一-鿿]+')
JUNK = re.compile(r'[\ufffd]|(?:[\u4e00-\u9fff]】){4}|(?:博彩|开?奖号码|时时彩|棋牌平台|'
                  r'娱乐城|体育投注|在线赌场|点击下载|复制链接|在线客服|免费注册|'
                  r'加盟热线|免责声明|友情链接|软件下载站|星级酒店预订|网上赌场|热线电话)')
TRAD = re.compile(r'[專業東絲兩嚴喪個豐臨為麗舉麼義樂習書買雲亞產親僅從體價眾會來們優'
                  r'傳關時國臺這開網頁學語對機經後電發動還過應點實將與權關現場錄廣給說]'
                  )
LOW = re.compile(r'(.)\1{5}')
BLACKLIST = re.compile('阅读原文|立即下载|上一页|下一页|上一篇|下一篇|版权所有|联系我们|手机号码|'
                       '转载.*注明|责任编辑|更多精彩|扫描二维码|关注公众号|评论内容|点击进入|'
                       '注册会员|浏览次数|您的位置|登录注册|推荐阅读|在线咨询|网友评论|点击查看')


def lccc(path):
    with gzip.open(path, 'rt', encoding='utf-8') as f:
        for row in f:
            yield from (s.replace(' ', '') for s in json.loads(row))


def fineweb(path, jobs, job):
    import pyarrow.parquet as pq
    f = pq.ParquetFile(path)
    groups = list(range(job*f.num_row_groups//jobs, (job+1)*f.num_row_groups//jobs))
    if path.name=='fw-00002.parquet':
        groups = [g for g in groups if g>=32]  # reserved for rank calibration
    for batch in f.iter_batches(columns=['text','language_score'], row_groups=groups,
                                batch_size=1000, use_threads=False):
        for doc, score in zip(batch.column(0).to_pylist(), batch.column(1).to_pylist()):
            if score >= .85 and 80 <= len(doc) <= 60000:
                yield doc


def process(task):
    path, exclude, dest, jobs, job = task
    ban = set(exclude.read_text(encoding='utf-8').splitlines()) if exclude else set()
    stats = Counter()
    is_chat = path.name.startswith('lccc')
    texts = lccc(path) if is_chat else fineweb(path, jobs, job)
    with dest.open('w', encoding='utf-8', buffering=2**20) as out:
        for doc in texts:
            stats['documents'] += 1
            if not is_chat:
                if JUNK.search(doc[:1400]) or len(TRAD.findall(doc[:500])) >= 5:
                    stats['filtered_docs'] += 1
                    continue
            clauses = CLAUSE.findall(doc)
            accepted = []
            for s in clauses:
                if not 2 <= len(s) <= 96 or LOW.search(s):
                    continue
                if s in ban:
                    stats['heldout'] += 1
                    continue
                if not is_chat and BLACKLIST.search(s):
                    continue
                accepted.append(s)
            if accepted:
                stats['clauses'] += len(accepted)
                block = '\n'.join(accepted) + '\n'
                stats['chars'] += len(block) - len(accepted)
                out.write(block)
    return dest.name, dict(stats)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('raw', type=Path)
    p.add_argument('out', type=Path)
    p.add_argument('--exclude', type=Path)
    p.add_argument('--workers', type=int, default=5)
    p.add_argument('--shards', type=int, default=2)
    p.add_argument('--start', type=int, default=0)
    a = p.parse_args()
    a.out.mkdir(exist_ok=True, parents=True)
    files = ([a.raw/'lccc_train.gz'] if a.start==0 else []) + [a.raw/f'fw-{i:05}.parquet' for i in range(a.start,a.shards)]
    tasks = []
    for path in files:
        n = 1 if path.name.startswith('lccc') else 8
        for i in range(n):
            tasks.append((path, a.exclude, a.out/f'{path.stem}-{i:02}.txt', n, i))
    stats = {}
    with ProcessPoolExecutor(a.workers) as pool:
        for name, s in pool.map(process, tasks):
            stats[name] = s
            print(name, s, flush=True)
    (a.out/'stats.json').write_text(json.dumps(stats, indent=2)+'\n')
    print('Total', sum(s['chars'] for s in stats.values()))


if __name__ == '__main__':
    main()
