"""python parts.py [NNN ...]: fighters/MODEL/parts.json for every .glb: which model parts show, and when.
forms   node -> bit mask of the forms it belongs to (1 = normal, 2 = second form), from OpCharaTransformInfo in the model's $TRE
hidden  nodes hidden unless a motion shows them: names starting "bind" (rule read from the motions, Likely), eyelids at frame 0 of facial_eye
motions animation name in the .glb -> node -> [[frame, 0 or 1], ...]; an empty list = shown for the whole motion
shadow_only parts that only cast a shadow (one fighter's energy ball)
fov     animation name -> [[frame, radians], ...] of its camera. Nodes are paths; a mesh belongs to every node its jstars_path starts with."""
import glob, json, os, struct, sys
import stage_to_godot as s, stage_tree, visibility
import motion_files, settings
srd = s.srd
for g in sorted(glob.glob(os.path.join(settings.MODELS, '*.glb'))):
    if sys.argv[1:] and os.path.basename(g)[:3] not in sys.argv[1:]: continue
    n = os.path.basename(g)[:-4]; folder = os.path.join(settings.DATA, n[:3])
    out = {'forms': {}, 'hidden': [], 'motions': {}, 'fov': {}, 'shadow_only': []}; nodes = []
    for tag, d, sub in srd.blocks(open(os.path.join(folder, n + '_01p_PS3.srd'), 'rb').read()):
        if tag == '$TRE':
            nodes = [x['name'] for x in stage_tree.tree(d, sub)]
            out['shadow_only'] = [x['name'] for x in stage_tree.tree(d, sub) if x['attr'].get('OpbbShadowCaster') == (2,)]
            for k, v in stage_tree.attributes(sub).items():
                if k.endswith(':OpCharaTransformInfo'): out['forms'][k.rsplit(':', 1)[0]] = struct.unpack('>I', v)[0]
    out['hidden'] = [x for x in nodes if x.split('|')[-1].lower().startswith('bind')]
    have = {a for a in motion_files.animations(g)}
    for name, path in motion_files.motions_of(folder):
        for node, (kind, keys, last) in visibility.read(open(path, 'rb').read()).items():
            keys = [[round(f, 3), round(v, 5)] for f, v in keys]
            if kind == 0 and node in nodes:
                if name in have: out['motions'].setdefault(name, {})[node] = keys
                if name.startswith('facial_eye') and keys and keys[0][1] == 0 and node not in out['hidden']: out['hidden'].append(node)
            elif kind and name in have: out['fov'][name] = keys or [[0, round(last, 5)]]
    json.dump(out, open(os.path.join(settings.FIGHTERS, n, 'parts.json'), 'w'), separators=(',', ':'))
    print(n, 'forms', out['forms'], 'hidden', [x.split('|')[-1] for x in out['hidden']], 'motions', len(out['motions']), 'cameras', len(out['fov']))
