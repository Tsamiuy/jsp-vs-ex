"""Builds the shaders of all converted stages and fighters once, so that the first match on a stage does not wait for
them.

    python make_ready_shaders.py --live <the live project folder> --godot <Godot .exe> --out <folder for the result>

Start the live way once before this, so that the start script has put its files into the live project folder. Give
the result to play_in_godot.py with --ready-shaders. Godot runs in a window behind the others, with a user folder of
its own (<out>.work), so nothing in your normal Godot folder changes. Run it again after stages or fighters were
converted again: only new shaders take time then. The result fits this Godot version, Godot's Direct3D 12 driver and
these files; the graphics card's own part is still built on the player's PC.
--also <folder>  adds a shader_cache folder that real matches filled (sky, light and effect shaders that are made
                 while playing).
"""
import argparse, glob, os, subprocess, sys, time
from play_in_godot import atomic_file, walk_error

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--live', required=True)
    ap.add_argument('--godot', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--also', action='append', default=[])
    a = ap.parse_args()
    live, out = os.path.abspath(a.live), os.path.abspath(a.out)
    for p in (os.path.join(live, 'live_play.gd'), os.path.abspath(a.godot)):
        if not os.path.isfile(p):
            print('no file ' + p)
            return 2
    for f in glob.glob(os.path.join(glob.escape(HERE), 'live', '*')):
        if os.path.isfile(f):
            atomic_file(os.path.join(live, os.path.basename(f)), src=f)
    atomic_file(os.path.join(live, 'runtime_play.gd'), src=os.path.join(HERE, 'project', 'play.gd'))
    work = out + '.work'
    os.makedirs(work, exist_ok=True)
    env = dict(os.environ, APPDATA=work)
    log = os.path.join(work, 'log.txt')
    print('building, this takes a quarter of an hour or more the first time; progress is in ' + log)
    t = time.time()
    cfg = os.path.join(live, 'override.cfg')   # read by Godot at its start only: minimised, without the focus
    # Restore by renaming so a full disk cannot prevent writing the original contents back.
    backup = cfg + '.before-shaders'
    if os.path.lexists(backup):
        print('A previous run left %s. Restore it as %s before trying again.' % (backup, cfg))
        return 2
    had = os.path.isfile(cfg)
    try:
        if had:
            os.rename(cfg, backup)
        atomic_file(cfg, data=b'[display]\n\nwindow/size/mode=1\nwindow/size/no_focus=true\n')
        with open(log, 'w') as f:
            code = subprocess.call([os.path.abspath(a.godot), '--path', live, '--audio-driver', 'Dummy', '--max-fps',
                    '60', 'res://make_shaders.tscn'], env=env, stdout=f, stderr=subprocess.STDOUT, cwd=live,
                    creationflags=getattr(subprocess, 'BELOW_NORMAL_PRIORITY_CLASS', 0))
    finally:
        if had and os.path.isfile(backup):
            os.replace(backup, cfg)
        elif not had and os.path.isfile(cfg):
            os.remove(cfg)
    done = ''
    errors = False
    with open(log, errors='replace') as f:
        for line in f:
            if line.startswith('done:'):
                done = line.strip()
            if 'SHADER ERROR:' in line or 'SCRIPT ERROR:' in line:
                errors = True
    if code or errors or not done:
        print('not finished (exit %d), nothing copied. See %s' % (code, log))
        return 1
    n = size = 0
    sources = glob.glob(os.path.join(glob.escape(work), 'Godot', 'app_userdata', '*', 'shader_cache'))
    if not sources:
        print('No shader cache in %s. See %s' % (work, log))
        return 1
    mark = os.path.join(out, 'made.txt')
    if os.path.isfile(mark):
        os.remove(mark)
    found = False
    for src in sources + [os.path.abspath(p) for p in a.also]:
        for d, _, files in os.walk(src, onerror=walk_error):
            for f in files:
                if f == 'made.txt' or f.endswith('.part'):
                    continue
                found = True
                dst = os.path.join(out, os.path.relpath(d, src), f)
                if not os.path.exists(dst):
                    atomic_file(dst, src=os.path.join(d, f))
    if not found:
        print('No shader files found. See ' + log)
        return 1
    for d, _, files in os.walk(out, onerror=walk_error):
        for f in files:
            n += 1
            size += os.path.getsize(os.path.join(d, f))
    atomic_file(mark, data=('%d\n' % time.time_ns()).encode('ascii'))
    print('%s; %d files, %.0f MB in %s after %.0f s' % (done, n, size / 1e6, out, time.time() - t))
    return 0


if __name__ == '__main__':
    sys.exit(main())
