"""Runs every step for a live match, after prepare.py.
    python build_all.py [NNN ...]            all characters, or only these numbers (028 = Gintoki, 205 = a Support)
    python build_all.py --from shaders ...   start again at one step: unpack models shaders parts names effects
Sounds are not part of it: the running game plays its own (sounds.py writes them as .wav files if you want them)."""
import os, subprocess, sys, time
import settings as S

STEPS = ('unpack', 'models', 'shaders', 'parts', 'names', 'effects')


def main():
    args = sys.argv[1:]
    first = 'unpack'
    if '--from' in args:
        i = args.index('--from')
        first = args[i + 1]
        del args[i:i + 2]
    if first not in STEPS:
        sys.exit('steps: ' + ' '.join(STEPS))
    run = lambda *a: subprocess.run([sys.executable, *a], cwd=S.KIT, check=True)
    blender = lambda file, *a: subprocess.run([S.BLENDER, '-b', '--factory-startup', '--python-exit-code', '1', '-P',
            os.path.join(S.KIT, file), '--', *a], cwd=S.KIT, check=True)
    for step in STEPS[STEPS.index(first):]:
        t = time.time()
        print('==', step, flush=True)
        if step == 'unpack':
            run('unpack.py', *args)
        elif step == 'models':
            blender('build_models.py', *args)
        elif step == 'shaders':
            run('fighter_shaders.py', *args)
            blender('vertex_colours.py', *args)   # its models are the ones whose shaders ask for the colours
            run('share_fighter_shaders.py', S.FIGHTERS)
        elif step == 'parts':
            run('parts.py', *args)
        elif step == 'names':
            run('motion_names.py', *args)
            run('names_for_godot.py', *args)
        elif step == 'effects':
            run('export_effects.py', 'shared', *(args or S.FIGHTER_NUMBERS + S.SUPPORT_NUMBERS))
        print('== %s done, %.0f s' % (step, time.time() - t), flush=True)


main()
