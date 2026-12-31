"""Run Youmo-IME (v0.8.1 Rust engine) on HL-IME MSPY benchmark TSVs."""
from __future__ import annotations
import argparse
import subprocess
from pathlib import Path
from score_tsv import load_gold, load_pred, summarize


def to_youmo_set(src: Path, dst: Path, tag: str = 'bench'):
    rows = load_gold(src)
    with dst.open('w', encoding='utf-8') as f:
        for code, ref, left, _ in rows:
            if left:
                f.write(f'{code}\t{ref}\t{tag}\t{left}\n')
            else:
                f.write(f'{code}\t{ref}\t{tag}\n')
    return rows


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('out', type=Path)
    p.add_argument('files', nargs='+', type=Path)
    p.add_argument('--tier', choices=('low', 'medium', 'high'), default='high')
    p.add_argument('--threads', type=int, default=4)
    p.add_argument('--typos', choices=('on', 'off'), default='on')
    p.add_argument('--neighbours', choices=('on', 'off'), default='off')
    p.add_argument('--corrections', default='')
    p.add_argument('--sp-abbrev', default='0')
    p.add_argument('--eval-bin', type=Path,
                   default=Path('work/sota/youmo/repo/lib/engine-rs/target/release/youmo-eval'))
    p.add_argument('--engine-dir', type=Path,
                   default=Path('work/sota/youmo/pack/engine'))
    args = p.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    data = args.engine_dir / 'pinyin.data'

    for src in args.files:
        yset = args.out / f'{src.stem}.yset.tsv'
        ypred = args.out / f'{src.stem}.youmo_{args.tier}.tsv'
        gold = to_youmo_set(src, yset, src.stem)
        cmd = [
            str(args.eval_bin), 'pinyin', str(data), str(yset), str(ypred),
            '--scheme', 'ms', '--latin', 'off',
            '--typos', args.typos, '--neighbours', args.neighbours,
            '--threads', str(args.threads),
        ]
        if args.sp_abbrev == 'off':
            cmd += ['--sp-abbrev', 'off']
        if args.corrections:
            cmd += ['--corrections', args.corrections]
        if args.tier != 'low':
            cmd += ['--tier', args.tier, '--models', str(args.engine_dir)]
        else:
            cmd += ['--tier', 'low']
        subprocess.run(cmd, check=True)
        preds = load_pred(ypred, 'youmo')
        res = summarize(f'youmo-{args.tier}:{src.stem}', gold, preds)
        # Also compute final-keystroke latency
        last_ms = []
        with ypred.open(encoding='utf-8') as f:
            for line in f:
                parts = line.rstrip('\r\n').split('\t')
                us = [int(x) for x in parts[1].split(',') if x] if len(parts) > 1 else [0]
                last_ms.append((us[-1] if us else 0) / 1000.0)
        last_ms.sort()
        last_mean = sum(last_ms) / max(1, len(last_ms))
        last_p95 = last_ms[max(0, int(0.95 * len(last_ms)) - 1)]
        print(f"{res['label']} N={res['N']} Top1={res['Top1']:.3f} Top2={res['Top2']:.3f} "
              f"Top5={res['Top5']:.3f} CER={res['CER']:.3f} errors={res['errors']} "
              f"replay_mean={res['mean_ms']:.3f} replay_p95={res['p95_ms']:.3f} "
              f"lastkey_mean={last_mean:.3f} lastkey_p95={last_p95:.3f} ms", flush=True)


if __name__ == '__main__':
    main()
