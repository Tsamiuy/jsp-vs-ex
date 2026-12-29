"""First step: checks the folders, writes settings.json, adds the J-Stars reader to a copy of Spindle, builds the two
shader decompilers and copies the Godot scene.
    python prepare.py --game DIR --install DIR --spindle DIR --blender blender.exe --out DIR
--game     folder with partition_op_character_ps3.cpk and partition_op_battle_ps3.cpk (USRDIR/data/PS3 of the installed game)
--install  folder of your built PC port (its toolkit, compiler and FFmpeg files are used, nothing in it is changed)
--spindle  an unpacked copy of Spindle (the folder that holds README.md and spindle/)
--out      where everything made from the game goes; needs about 3 GB for all characters"""
import argparse, json, os, shutil, subprocess, sys
KIT = os.path.dirname(os.path.abspath(__file__))


def need(path, what):
    if not os.path.exists(path):
        sys.exit('not found: %s (%s)' % (path, what))
    return path


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for a in ('game', 'install', 'spindle', 'blender', 'out'):
        p.add_argument('--' + a, required=True)
    s = {k: os.path.abspath(v) for k, v in vars(p.parse_args()).items()}
    need(os.path.join(s['game'], 'partition_op_character_ps3.cpk'), 'the game\'s character archive')
    need(os.path.join(s['game'], 'partition_op_battle_ps3.cpk'), 'the game\'s battle archive')
    need(s['blender'], 'Blender')
    need(os.path.join(s['spindle'], 'spindle', 'core', 'cli.py'), 'Spindle')
    kit_in = os.path.join(s['install'], 'ps3recomp')
    video = need(os.path.join(kit_in, 'libs', 'video'), 'the toolkit inside the port')
    clang = need(os.path.join(s['install'], 'toolchain', 'llvm-mingw', 'bin', 'clang.exe'), 'the port\'s compiler')
    out = s['out']
    tools = os.path.join(out, 'tools')
    os.makedirs(tools, exist_ok=True)

    here = os.path.join(out, 'spindle')
    shutil.copytree(s['spindle'], here, dirs_exist_ok=True, ignore=shutil.ignore_patterns('.git', '__pycache__'))
    shutil.copytree(os.path.join(KIT, 'spindle-jstars', 'spindle'), os.path.join(here, 'spindle'), dirs_exist_ok=True)
    print('reader added to', here)

    for name, front, part in (('fpdec', 'main.c', 'rsx_fp_decompiler.c'), ('vpdec', 'vmain.c', 'rsx_vp_decompiler.c')):
        exe = os.path.join(tools, name + '.exe')
        subprocess.run([clang, '-O2', '-w', '-static', '-o', exe, os.path.join(KIT, 'fpdec', front),
                os.path.join(video, part), '-I', video, '-I', os.path.join(kit_in, 'include'), '-I',
                os.path.join(kit_in, 'include', 'ps3emu')], check=True)
        print('built', exe)

    shutil.copytree(os.path.join(KIT, 'live'), os.path.join(out, 'live'), dirs_exist_ok=True)
    print('Godot scene in', os.path.join(out, 'live'))
    del s['spindle']
    json.dump(s, open(os.path.join(KIT, 'settings.json'), 'w', encoding='utf-8'), indent=1)
    print('settings.json written')


main()
