"""Shows one converted stage in Godot and saves pictures of it beside its folder (live/stageNN_*.png).
    python show_stage.py --godot GODOT.exe NN [--hold SECONDS]      --hold keeps the window open afterwards"""
import argparse, os, subprocess, sys
import common
from common import settings

p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
p.add_argument('--godot', required=True)
p.add_argument('stage')
p.add_argument('--hold', type=int, default=0)
a = p.parse_args()
if not os.path.isfile(os.path.join(settings.LIVE, 'stage' + a.stage, 'scene.json')):
    sys.exit('stage %s is not converted yet: python build_stages.py %s' % (a.stage, a.stage))
# all settings of the viewer are listed at the top of live/stage_view.gd
env = dict(os.environ, STAGE='res://stage' + a.stage, FIGHTERS='none', HOLD=str(a.hold) if a.hold else '')
sys.exit(subprocess.run([a.godot, '--path', settings.LIVE, 'res://stage_view.tscn'], env=env).returncode)
