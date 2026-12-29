#!/usr/bin/env python3
"""The picture times of the Godot run: the recorder (glue/frame_times.h, built with cc) and the reader (runtime/frame_times.py).

    python3 godot/tests/frame_times_test.py [SCRATCH]          needs a C compiler (cc)
"""
import os, pathlib, shutil, subprocess, sys, tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'runtime'))
sys.dont_write_bytecode = True
import frame_times as ft

failed = 0


def ok(what, good):
    global failed
    print(('ok    ' if good else 'FAIL  ') + what)
    failed += not good


def write(p, game, godot):
    p.write_text('side,picture,at_ms,cpu_ms,wait_ms\n' + ''.join('game,%d,%f,%f,%f\n' % r for r in game) + ''.join('godot,%d,%f,%f,0\n' % r for r in godot))
    return str(p)


def main():
    s = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp(prefix='jsp_times_')).resolve()
    exe = s / 'times'
    subprocess.check_call([os.environ.get('CC', 'cc'), '-O2', '-Wall', '-Wextra', '-Werror', '-pthread', str(HERE / 'frame_times_test.c'), '-o', str(exe)])
    clean = {k: v for k, v in os.environ.items() if k != 'JSP_FRAME_TIMES'}
    r = subprocess.run([str(exe), 'off'], cwd=s, env=clean, capture_output=True, text=True)
    ok('off without the switch, and silent', r.returncode == 0 and not r.stderr and not list(s.glob('*.csv')))
    out = s / 'a.csv'
    subprocess.check_call([str(exe)], env=dict(clean, JSP_FRAME_TIMES=str(out)))
    rows = ft.read(str(out)); g = rows['game']
    ok('every row of both sides is there, none after the end', [r[0] for r in g] == list(range(1, 2001)) and len(rows['godot']) == 1800)
    ok('work counts as processor time (%.2f ms for 5)' % g[1][2], 4.9 < g[1][2] < 6)
    ok('standing still does not (%.2f ms in %.1f)' % (g[2][2], g[2][1] - g[1][1]), g[2][2] < 2 and g[2][1] - g[1][1] >= 20)
    ok('the wait is kept', g[2][3] == 7.25 and g[1][3] == 0)
    m = ft.measure(rows)
    ok('pictures Godot never took are counted', m['never shown'] == 199)          # 10, 20 ... 1990; 2000 lies after the last one taken
    full = subprocess.run([str(exe), 'full'], env=dict(clean, JSP_FRAME_TIMES=str(out)), capture_output=True, text=True)
    ok('a full store is said, not hidden', '2000 rows did not fit' in full.stderr and len(ft.read(str(out))['game']) == 1 << 17)
    no = subprocess.run([str(exe)], env=dict(clean, JSP_FRAME_TIMES=str(s / 'no' / 'x.csv')), capture_output=True, text=True)
    ok('a file that cannot be written is said', no.returncode == 0 and 'cannot write' in no.stderr)

    # 100 pictures 33 ms apart, taken 4 ms later; picture 50 is 60 ms late on Godot's side
    even = [(n, n * 33.0, 8.0, 0.0) for n in range(1, 101)]
    p = write(s / 'late.csv', even, [(n, n * 33.0 + (64 if n == 50 else 70 if n == 51 else 4), 3.0) for n in range(1, 101)])
    m = ft.measure(ft.read(p)); d = dict(m['rows'])
    ok('the middle hides one late picture, the worst does not', ft.part(d['between pictures, Godot'], 50) == 33 and ft.part(d['between pictures, Godot'], 100) == 93)
    ok('the way from the game to Godot is found by picture number', ft.part(d['from the game to Godot'], 50) == 4 and max(d['from the game to Godot']) == 70)
    ok('nearest rank', [ft.part(range(1, 101), q) for q in (50, 95, 99, 100)] == [50, 95, 99, 100] and ft.part([7], 50) == 7)
    ok('--from and --to cut both sides', len(ft.read(p, 1, 2)['game']) == 30)
    empty = write(s / 'empty.csv', [], [])
    ok('an empty file is said and fails', ft.measure(ft.read(empty)) is None and subprocess.run([sys.executable, str(HERE.parent / 'runtime' / 'frame_times.py'), empty], capture_output=True).returncode == 1)
    print(ft.show('late.csv', m))
    if len(sys.argv) < 2: shutil.rmtree(s, ignore_errors=True)
    print('RESULT: ' + ('FAILED, %d' % failed if failed else 'ok'))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
