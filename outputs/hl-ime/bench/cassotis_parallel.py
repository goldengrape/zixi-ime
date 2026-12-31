"""Parallel wrapper around cassotis.py using isolated independent engine sockets."""
from __future__ import annotations
import argparse
from concurrent.futures import ProcessPoolExecutor
import json
import os
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import cassotis
from score_tsv import load_gold, load_pred, summarize


def run_shard(task):
    idx, prefix, rows, omp_threads = task
    import time
    time.sleep(idx * 1.2)
    os.environ['OMP_NUM_THREADS'] = str(omp_threads)
    os.environ['ORT_NUM_THREADS'] = str(omp_threads)
    out = []
    with cassotis.engine(Path(prefix)) as client:
        for code, _, left, _ in rows:
            out.append(json.dumps(client.replay(code, left), ensure_ascii=False, separators=(',', ':')))
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('prefix', type=Path)
    p.add_argument('out', type=Path)
    p.add_argument('files', nargs='+', type=Path)
    p.add_argument('--workers', type=int, default=8)
    p.add_argument('--omp-threads', type=int, default=2)
    p.add_argument('--limit', type=int, default=0)
    args = p.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    prefix = str(args.prefix.resolve())

    for src in args.files:
        gold = load_gold(src)
        if args.limit > 0:
            gold = gold[:args.limit]
        w = min(args.workers, max(1, len(gold)))
        shards = [gold[i * len(gold) // w:(i + 1) * len(gold) // w] for i in range(w)]
        tasks = [(i, prefix, sh, args.omp_threads) for i, sh in enumerate(shards) if sh]
        merged = []
        with ProcessPoolExecutor(max_workers=len(tasks)) as pool:
            for part in pool.map(run_shard, tasks):
                merged.extend(part)
        dst = args.out / f'{src.stem}.cassotis.jsonl'
        dst.write_text('\n'.join(merged) + '\n', encoding='utf-8')
        preds = load_pred(dst, 'jsonl')
        res = summarize(f'cassotis-2.13.0:{src.stem}(N={len(gold)})', gold, preds)
        # Also compute final-keystroke latency
        last_ms = []
        for line in merged:
            us = json.loads(line).get('us', [])
            last_ms.append((us[-1] if us else 0) / 1000.0)
        last_ms.sort()
        last_mean = sum(last_ms) / max(1, len(last_ms))
        last_p95 = last_ms[max(0, int(0.95 * len(last_ms)) - 1)]
        print(f"{res['label']} Top1={res['Top1']:.3f} Top2={res['Top2']:.3f} Top5={res['Top5']:.3f} "
              f"CER={res['CER']:.3f} errors={res['errors']} replay_mean={res['mean_ms']:.3f} "
              f"replay_p95={res['p95_ms']:.3f} lastkey_mean={last_mean:.3f} lastkey_p95={last_p95:.3f} ms",
              flush=True)


if __name__ == '__main__':
    main()
