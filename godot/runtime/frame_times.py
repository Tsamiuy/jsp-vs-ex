"""Says how evenly the game ran inside Godot, from the files play_in_godot.py --times writes.

    python frame_times.py times-bridge.csv [times-draw.csv ...] [--from SECONDS] [--to SECONDS]

One block for each file. Times are milliseconds: the middle value, then the value 95 and 99 of 100 pictures stay under, then the worst.
The slow ones matter more than the middle. Leave the start and the loading out with --from and --to, and compare only runs
of the same part on the same PC.
"""
import argparse, csv, sys

BLOCK = 12          # pictures; the middle values of such blocks show whether a run was steady or drifted


def part(v, p):
    """The value that p of 100 stay at or under (nearest rank)."""
    v = sorted(v)
    return v[max(0, -(-len(v) * p // 100) - 1)]


def read(path, first=0.0, last=None):
    rows = {'game': [], 'godot': []}
    with open(path, newline='', encoding='utf-8') as f:
        for r in csv.DictReader(f):
            at = float(r['at_ms'])
            if at >= first * 1000 and (last is None or at <= last * 1000):
                rows[r['side']].append((int(r['picture']), at, float(r['cpu_ms']), float(r['wait_ms'])))
    return rows


def measure(rows):
    game, godot = rows['game'], rows['godot']
    if len(game) < 2 or len(godot) < 2: return None
    made = {n: at for n, at, _, _ in game}
    taken = {n for n, _, _, _ in godot}
    gaps = lambda s: [b[1] - a[1] for a, b in zip(s, s[1:])]
    # the pictures at both ends may have their other half outside the chosen part
    inner = [n for n in made if godot[0][0] <= n <= godot[-1][0]]
    g = gaps(godot)
    mids = [part(g[i:i + BLOCK], 50) for i in range(0, len(g) - BLOCK + 1, BLOCK)]
    return {'pictures': len(game), 'seconds': (game[-1][1] - game[0][1]) / 1000,
            'never shown': sum(n not in taken for n in inner),
            'waits': sum(w > 0 for _, _, _, w in game), 'waited': sum(w for _, _, _, w in game),
            'blocks': (min(mids), max(mids)) if mids else None,
            'rows': [('between pictures, game', gaps(game)), ('between pictures, Godot', g),
                     ('processor, game side', [c for _, _, c, _ in game[1:]]), ("drawing, Godot's side", [c for _, _, c, _ in godot]),
                     ('from the game to Godot', [at - made[n] for n, at, _, _ in godot if n in made])]}


def show(path, m):
    if not m: return '%s: fewer than two pictures in this part' % path
    out = ['%s: %d pictures in %.1f s (%.1f a second), %d never shown' % (path, m['pictures'], m['seconds'], (m['pictures'] - 1) / m['seconds'] if m['seconds'] else 0, m['never shown']),
           '  %-26s %8s %8s %8s %8s' % ('', 'middle', '95 %', '99 %', 'worst')]
    out += ['  %-26s %8.2f %8.2f %8.2f %8.2f' % ((name,) + tuple(part(v, p) for p in (50, 95, 99, 100))) for name, v in m['rows'] if v]
    out.append('  the game waited for Godot %d times, %.0f ms in all' % (m['waits'], m['waited']))
    if m['blocks']: out.append('  middle of each %d pictures: from %.2f to %.2f' % ((BLOCK,) + m['blocks']))
    return '\n'.join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('files', nargs='+')
    ap.add_argument('--from', dest='first', type=float, default=0.0, metavar='SECONDS')
    ap.add_argument('--to', dest='last', type=float, metavar='SECONDS')
    a = ap.parse_args()
    bad = 0
    for p in a.files:
        m = measure(read(p, a.first, a.last)); bad += m is None
        print(show(p, m))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
