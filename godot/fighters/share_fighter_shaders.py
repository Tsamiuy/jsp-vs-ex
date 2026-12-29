# One set of shader files for all fighters: programs that are the same, or differ only in numbers, share one file.
# python share_fighter_shaders.py FIGHTERS_FOLDER (after fighter_to_godot.py; run it again whenever a fighter was
# converted)
# Writes FIGHTERS_FOLDER/_shaders and points every fighter.json there; "own_shader" keeps the fighter's own file.
# A material's "values" are uniforms the scene has to set. "new " in front: for shader_new; "see " in front: for
# shader_see, the see-through meshes.
import glob, json, os, sys
import look_params
top = sys.argv[1]
out = os.path.join(top, '_shaders')
os.makedirs(out, exist_ok=True)
shared, info = look_params.SharedShaders(out), {}
SHADERS = 'shader', 'shader_new', 'shader_see'
for p in sorted(glob.glob(os.path.join(glob.escape(top), '*', 'fighter.json'))):
    info[p] = json.load(open(p))
    for name, m in info[p]['materials'].items():
        for k in SHADERS:
            if k not in m:
                continue
            own = m.setdefault('own_' + k, m[k])
            shared.add('%s/%s%s' % (os.path.basename(os.path.dirname(p)), name, k[6:]),
                    open(os.path.join(os.path.dirname(p), own)).read())
files = shared.finish()
for p, j in info.items():
    for name, m in j['materials'].items():
        m['values'] = {k: v for k, v in m.get('values', {}).items() if not k.startswith(('n_', 'new ', 'see '))}
        for k in SHADERS:
            if k not in m:
                continue
            fn, numbers = files['%s/%s%s' % (os.path.basename(os.path.dirname(p)), name, k[6:])]
            m[k] = '../_shaders/' + fn
            m['values'].update({(k[7:] + ' ' if k[6:] else '') + u: v for u, v in numbers.items()})
    json.dump(j, open(p, 'w'), indent=1)
print(len(info), 'fighters,', shared.report)
