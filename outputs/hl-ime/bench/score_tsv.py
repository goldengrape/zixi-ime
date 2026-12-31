"""Unified evaluator for any IME prediction TSV / JSONL against ground-truth TSV."""
from __future__ import annotations
import argparse
import json
import math
from pathlib import Path


def levenshtein(a: str, b: str) -> int:
    if a == b:
        return 0
    if not a:
        return len(b)
    if not b:
        return len(a)
    row = list(range(len(b) + 1))
    for ch in a:
        last = row[0]
        row[0] += 1
        for j, cb in enumerate(b, 1):
            diag = last + (ch != cb)
            last = row[j]
            row[j] = min(diag, 1 + min(last, row[j - 1]))
    return row[-1]


def load_gold(path: Path):
    rows = []
    with path.open(encoding='utf-8') as f:
        for line in f:
            line = line.rstrip('\r\n')
            if not line or line.startswith('#'):
                continue
            parts = line.split('\t')
            rows.append((parts[0], parts[1], parts[2] if len(parts) > 2 else '', parts[4] if len(parts) > 4 else ''))
    return rows


def load_pred(path: Path, fmt: str):
    preds = []
    with path.open(encoding='utf-8') as f:
        for line in f:
            line = line.rstrip('\r\n')
            if not line:
                continue
            if fmt == 'jsonl':
                obj = json.loads(line)
                cands = obj.get('candidates') or ([obj['committed']] if obj.get('committed') else [])
                ms = sum(obj.get('us', [])) / 1000.0
                preds.append((ms, cands))
            elif fmt == 'youmo':
                parts = line.split('\t')
                us = [int(x) for x in parts[1].split(',') if x] if len(parts) > 1 else []
                ms = sum(us) / 1000.0
                cands = [c.replace(' ', '') for c in parts[2:]]
                preds.append((ms, cands))
            else:
                parts = line.split('\t')
                ms = float(parts[2]) if len(parts) > 2 else 0.0
                cands = parts[3:]
                preds.append((ms, cands))
    return preds


def summarize(label: str, gold, preds):
    assert len(gold) == len(preds), f'length mismatch: gold={len(gold)} pred={len(preds)}'
    n = len(gold)
    t1 = t2 = t5 = oracle = empty = 0
    chars = errors = 0
    times = []
    for (_, ref, _, _), (ms, cands) in zip(gold, preds):
        chars += len(ref)
        top = cands[0] if cands else ''
        if not cands or not top:
            empty += 1
        errors += levenshtein(ref, top)
        for i, c in enumerate(cands):
            if c == ref:
                t1 += (i == 0)
                t2 += (i < 2)
                t5 += (i < 5)
                oracle += 1
                break
        times.append(ms)
    times.sort()
    q = lambda p: times[max(0, math.ceil(p * len(times)) - 1)] if times else 0.0
    mean_ms = sum(times) / len(times) if times else 0.0
    return {
        'label': label,
        'N': n,
        'Top1': round(100.0 * t1 / n, 3),
        'Top2': round(100.0 * t2 / n, 3),
        'Top5': round(100.0 * t5 / n, 3),
        'oracle': round(100.0 * oracle / n, 3),
        'CER': round(100.0 * errors / max(1, chars), 3),
        'errors': errors,
        'empty': empty,
        'mean_ms': round(mean_ms, 3),
        'p50_ms': round(q(0.50), 3),
        'p95_ms': round(q(0.95), 3),
    }


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('gold', type=Path)
    p.add_argument('pred', type=Path)
    p.add_argument('--fmt', choices=('hl', 'jsonl', 'youmo'), default='hl')
    p.add_argument('--label', default='')
    args = p.parse_args()
    gold = load_gold(args.gold)
    preds = load_pred(args.pred, args.fmt)
    res = summarize(args.label or args.pred.stem, gold, preds)
    print(f"{res['label']} N={res['N']} Top1={res['Top1']:.3f} Top2={res['Top2']:.3f} Top5={res['Top5']:.3f} "
          f"CER={res['CER']:.3f} errors={res['errors']} empty={res['empty']} "
          f"mean={res['mean_ms']:.3f} p50={res['p50_ms']:.3f} p95={res['p95_ms']:.3f} ms")
