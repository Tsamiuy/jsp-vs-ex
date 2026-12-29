"""Everything for the stages, after prepare.py of the fighters part.
    python build_stages.py --disc DIR [NN ...]       00 to 11, default all; --disc is needed the first time only
Steps per stage: unpack, convert. The result is live/stageNN in the output folder, and live/stageNNp for the smaller
stage of 2 Players."""
import argparse, os, shutil, subprocess, sys, time
import common
from common import settings


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--disc', help='the game disc or its folder (holds PS3_GAME)')
    p.add_argument('stages', nargs='*')
    a = p.parse_args()
    bad = [s for s in a.stages if s not in common.STAGES]
    if bad:
        sys.exit('no such stage: %s (00 to 11, two digits)' % ' '.join(bad))
    run = lambda *c: subprocess.run([sys.executable, *c], check=True)
    if a.disc:
        run(os.path.join(common.HERE, 'stage_look.py'), '--disc', a.disc)
    elif not os.path.isfile(os.path.join(settings.OUT, 'stage_look.json')):
        sys.exit('the light values are missing: give --disc the first time')
    shutil.copytree(os.path.join(common.HERE, 'live'), settings.LIVE, dirs_exist_ok=True)
    for st in a.stages or common.STAGES:
        t = time.time()
        run(os.path.join(common.HERE, 'unpack_stage.py'), st)
        for name in ['stage' + st] + ['stage%sp' % st] * (st in common.SMALLER):
            run(os.path.join(common.SHARED, 'stage_to_godot.py'), os.path.join(common.PACKED, name),
                    os.path.join(settings.LIVE, name))
        print('stage %s done, %.0f s' % (st, time.time() - t), flush=True)


main()
