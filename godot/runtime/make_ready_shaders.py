"""Builds the shaders of all converted stages and fighters once, so that the first match on a stage does not wait for them.

    python make_ready_shaders.py --live <the live project folder> --godot <Godot .exe> --out <folder for the result>

Start the live way once before this, so that the start script has put its files into the live project folder. Give the result to play_in_godot.py with --ready-shaders. Godot runs in a window behind the others, with a user folder of its own
(<out>.work), so nothing in your normal Godot folder changes. Run it again after stages or fighters were converted again: only
new shaders take time then. The result fits this Godot version, this graphics card driver family (Direct3D 12) and these files.
--also <folder>  adds a shader_cache folder that real matches filled (sky, light and effect shaders that are made while playing).
"""
import argparse, glob, os, shutil, subprocess, sys, time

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
    for f in glob.glob(os.path.join(HERE, 'live', '*')): shutil.copy2(f, live)
    shutil.copy2(os.path.join(HERE, 'project', 'play.gd'), os.path.join(live, 'runtime_play.gd'))
    work = out + '.work'
    os.makedirs(work, exist_ok=True)
    env = dict(os.environ, APPDATA=work)
    log = os.path.join(work, 'log.txt')
    print('building, this takes a quarter of an hour or more the first time; progress is in ' + log)
    t = time.time()
    cfg = os.path.join(live, 'override.cfg')                    # read by Godot at its start only: minimised, without the focus
    before = open(cfg).read() if os.path.isfile(cfg) else None
    with open(cfg, 'w') as f: f.write('[display]\n\nwindow/size/mode=1\nwindow/size/no_focus=true\n')
    with open(log, 'w') as f:
        subprocess.call([os.path.abspath(a.godot), '--path', live, '--audio-driver', 'Dummy', '--max-fps', '60', 'res://make_shaders.tscn'],
                        env=env, stdout=f, stderr=subprocess.STDOUT, cwd=live, creationflags=getattr(subprocess, 'BELOW_NORMAL_PRIORITY_CLASS', 0))
    if before is None: os.remove(cfg)
    else:
        with open(cfg, 'w') as f: f.write(before)
    done = [l.strip() for l in open(log, errors='replace') if l.startswith('done:')]
    if not done:
        print('not finished, nothing copied; the log says why: ' + log)
        return 1
    n = size = 0
    for src in glob.glob(os.path.join(work, 'Godot', 'app_userdata', '*', 'shader_cache')) + [os.path.abspath(p) for p in a.also]:
        for d, _, files in os.walk(src):
            for f in files:
                if f == 'made.txt': continue
                dst = os.path.join(out, os.path.relpath(d, src), f)
                if not os.path.exists(dst):
                    os.makedirs(os.path.dirname(dst), exist_ok=True)
                    shutil.copy2(os.path.join(d, f), dst)
    for d, _, files in os.walk(out):
        for f in files:
            n += 1
            size += os.path.getsize(os.path.join(d, f))
    with open(os.path.join(out, 'made.txt'), 'w') as f: f.write(time.strftime('%Y-%m-%d %H:%M:%S\n'))
    print('%s; %d files, %.0f MB in %s after %.0f s' % (done[-1], n, size / 1e6, out, time.time() - t))
    return 0


if __name__ == '__main__':
    sys.exit(main())
