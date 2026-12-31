"""Generate deterministic multi-granularity MSPY benchmarks (shorthand, mixed, typos)."""
from __future__ import annotations
import argparse
from hashlib import sha256
from pathlib import Path
import random

NEIGHBORS = {
    'q': 'wsz', 'w': 'qeas', 'e': 'wrsd', 'r': 'etdf', 't': 'ryfg',
    'y': 'tugh', 'u': 'yihj', 'i': 'uojk', 'o': 'ipkl', 'p': 'ol;',
    'a': 'qwsz', 's': 'weadzx', 'd': 'erfsxc', 'f': 'rtdgcv', 'g': 'tyfhvb',
    'h': 'yugjbn', 'j': 'uihknm', 'k': 'iojlm', 'l': 'opk;', ';': 'lp',
    'z': 'asx', 'x': 'zsdc', 'c': 'xdfv', 'v': 'cfgb', 'b': 'vghn',
    'n': 'bhjm', 'm': 'njk',
}


def load_tsv(path: Path):
    rows = []
    with path.open(encoding='utf-8') as f:
        for line in f:
            line = line.rstrip('\r\n')
            if not line:
                continue
            parts = line.split('\t')
            rows.append((parts[0], parts[1], parts[2] if len(parts) > 2 else ''))
    return rows


def dump_tsv(path: Path, rows):
    with path.open('w', encoding='utf-8') as f:
        for r in rows:
            print(*r, sep='\t', file=f)
    h = sha256(path.read_bytes()).hexdigest()[:16]
    print(f'{path.name}: N={len(rows)} sha256={h}')


def make_mixed_and_typos(long_rows, short_rows, seed_tag: str, n_long: int, n_short: int):
    rng = random.Random(f'hl-multigran-v1-{seed_tag}')

    # 1. Strict initial shorthand on short phrases (2..4 chars)
    abbr_strict = []
    for keys, ref, left in short_rows[:n_short]:
        if len(keys) == 2 * len(ref) and 2 <= len(ref) <= 6:
            ini = ''.join(keys[2 * i] for i in range(len(ref)))
            if ';' not in ini:
                abbr_strict.append((ini, ref, left) if left else (ini, ref))

    # 2. Mixed full-MSPY + initial shorthand on sentences (Dual-Granularity P2C protocol:
    # ~35% of syllables abbreviated to initial only, at least 1 abbreviated & 1 full syllable)
    abbr_mixed = []
    for keys, ref, left in long_rows[:n_long]:
        m = len(ref)
        if len(keys) != 2 * m or m < 4:
            continue
        syls = [keys[2 * i:2 * i + 2] for i in range(m)]
        k_drop = max(1, min(m - 1, round(m * 0.30)))
        cand_pos = [i for i in range(m) if syls[i][0] != ';']
        if len(cand_pos) < k_drop:
            continue
        chosen = set(rng.sample(cand_pos, k_drop))
        mixed = ''.join(syls[i][0] if i in chosen else syls[i] for i in range(m))
        abbr_mixed.append((mixed, ref))

    # 3. Realistic single-slip sentence typos:
    # 55% physical QWERTY neighbor substitution, 30% adjacent transposition, 15% missed key
    typos_sent = []
    for idx, (keys, ref, _) in enumerate(long_rows[:n_long]):
        if len(keys) < 8:
            continue
        r = rng.random()
        s = list(keys)
        if r < 0.55:
            valid_pos = [i for i, ch in enumerate(s) if ch in NEIGHBORS]
            pos = rng.choice(valid_pos)
            s[pos] = rng.choice(NEIGHBORS[s[pos]])
            kind = 'sub'
        elif r < 0.85:
            pos = rng.randrange(0, len(s) - 1)
            if s[pos] == s[pos + 1]:
                pos = (pos + 1) % (len(s) - 1)
            s[pos], s[pos + 1] = s[pos + 1], s[pos]
            kind = 'swap'
        else:
            pos = rng.randrange(0, len(s))
            del s[pos]
            kind = 'miss'
        noisy = ''.join(s)
        if noisy != keys:
            typos_sent.append((noisy, ref, '', kind))

    # 4. Short-word typos (3..4 chars, neighbor substitution or transposition)
    typos_word = []
    for keys, ref, left in short_rows:
        if len(ref) < 3 or len(keys) != 2 * len(ref):
            continue
        s = list(keys)
        if rng.random() < 0.6:
            valid_pos = [i for i, ch in enumerate(s) if ch in NEIGHBORS]
            pos = rng.choice(valid_pos)
            s[pos] = rng.choice(NEIGHBORS[s[pos]])
        else:
            pos = rng.randrange(0, len(s) - 1)
            s[pos], s[pos + 1] = s[pos + 1], s[pos]
        noisy = ''.join(s)
        if noisy != keys:
            typos_word.append((noisy, ref, left))
        if len(typos_word) >= min(2000, n_short):
            break

    return abbr_strict, abbr_mixed, typos_sent, typos_word


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('bench', type=Path)
    p.add_argument('out', type=Path)
    args = p.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)

    if (args.bench / 'dev.tsv').exists() and (args.bench / 'dev_short.tsv').exists():
        dev_long = load_tsv(args.bench / 'dev.tsv')
        dev_short = load_tsv(args.bench / 'dev_short.tsv')
        a1, a2, t1, t2 = make_mixed_and_typos(dev_long, dev_short, 'dev', 3000, 3000)
        dump_tsv(args.out / 'dev_abbr_strict.tsv', a1)
        dump_tsv(args.out / 'dev_abbr_mixed.tsv', a2)
        dump_tsv(args.out / 'dev_typos_sent.tsv', t1)
        dump_tsv(args.out / 'dev_typos_word.tsv', t2)

    if (args.bench / 'replay.tsv').exists() and (args.bench / 'short.tsv').exists():
        test_long = load_tsv(args.bench / 'replay.tsv')
        test_short = load_tsv(args.bench / 'short.tsv')
        a1, a2, t1, t2 = make_mixed_and_typos(test_long, test_short, 'test', 3000, 3000)
        dump_tsv(args.out / 'test_abbr_strict.tsv', a1)
        dump_tsv(args.out / 'test_abbr_mixed.tsv', a2)
        dump_tsv(args.out / 'test_typos_sent.tsv', t1)
        dump_tsv(args.out / 'test_typos_word.tsv', t2)


if __name__ == '__main__':
    main()
