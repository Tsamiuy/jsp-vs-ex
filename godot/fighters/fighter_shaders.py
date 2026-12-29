"""Game shaders and textures of every built model: calls fighter_to_godot.py for each .glb in models/.
    python fighter_shaders.py [NNN ...]"""
import glob, os, subprocess, sys
import settings as S
names = sorted(os.path.basename(p)[:-4] for p in glob.glob(glob.escape(S.MODELS) + '/*.glb'))
nums = sys.argv[1:]
bad = 0
names = [n for n in names if not nums or n[:3] in nums]
for m in names:
    r = subprocess.run([sys.executable, os.path.join(S.KIT, 'fighter_to_godot.py'), m, os.path.join(S.FIGHTERS, m)],
            capture_output=True, text=True)
    print(r.stdout.strip().split('\n')[-1] if r.returncode == 0 else 'FAILED ' + m + ' ' + r.stderr.strip()[-300:],
            flush=True)
    bad += r.returncode != 0
    for l in r.stdout.split('\n'):
        if 'NOSHADER' in l:
            print('  ' + l.strip())
print(len(names), 'models,', bad, 'failed')
sys.exit(bad > 0)
