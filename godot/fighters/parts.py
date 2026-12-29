"""python parts.py [NNN ...]: fighters/MODEL/parts.json for every .glb: which model parts show, and when.
Nodes are paths; a mesh belongs to every node its jstars_path starts with.
forms   node -> bit mask of the forms it belongs to (1 = normal, 2 = second form), from OpCharaTransformInfo in the
        model's $TRE
hidden  nodes hidden unless a motion shows them: bit 0 of the flags byte of the node in the $TRE is clear. Parts of
        a form are not listed: the form alone switches them
motions animation name in the .glb -> node -> [[frame, 0 or 1], ...]; an empty list = shown for the whole motion.
        Also the motions of the fighter's Ultimate Attack scenes (battle/ultimate_blast on the disc), which are not
        in the .glb: the live scene has their bones from the game and needs only what they show
shadow_only parts that only cast a shadow (one fighter's energy ball)
nodes   all nodes in the order of the file: the running game says for each if it is shown (live_play.gd, show_parts)
fov     animation name -> [[frame, radians], ...] of its camera (for use without the game; the
        live scene has the lens from the game)"""
import glob, json, os, re, struct, sys
import stage_to_godot as s, stage_tree, visibility
import jsarc, motion_files, settings
srd = s.srd


def scene_motions(num):
    """the .san files of the Ultimate Attack pack, under the name inside the file and its length in frames: cuts of
    one scene can share the name"""
    k = 'battle/ultimate_blast/ultimate_blast_%s_m.pak' % num
    out = []
    for f, b in battle.files(k) if battle.toc.get(k, (0, 0))[1] else []:
        if not b or b[:4] != b'$CFH' or b[0x10:0x14] != b'$ANM':
            continue
        name = re.search(rb'anim_([\w.]+)\.mb', b)
        if name:
            out.append(('%s %d' % (name[1].decode().split('_', 1)[-1], struct.unpack('>f', b[0x24:0x28])[0]), b))
    return out


battle = jsarc.Cpk('battle')
for g in sorted(glob.glob(os.path.join(glob.escape(settings.MODELS), '*.glb'))):
    if sys.argv[1:] and os.path.basename(g)[:3] not in sys.argv[1:]:
        continue
    n = os.path.basename(g)[:-4]
    folder = os.path.join(settings.DATA, n[:3])
    out = {'forms': {}, 'hidden': [], 'motions': {}, 'fov': {}, 'shadow_only': []}
    nodes = []
    for tag, d, sub in srd.blocks(open(os.path.join(folder, n + '_01p_PS3.srd'), 'rb').read()):
        if tag == '$TRE':
            nodes = [x['name'] for x in stage_tree.tree(d, sub)]
            at = struct.unpack('>H', d[4:6])[0]
            out['nodes'] = nodes
            out['hidden'] = [x for i, x in enumerate(nodes) if not d[at + 16 * i + 11] & 1]
            out['shadow_only'] = [x['name'] for x in stage_tree.tree(d, sub)
                    if x['attr'].get('OpbbShadowCaster') == (2,)]
            for k, v in stage_tree.attributes(sub).items():
                if k.endswith(':OpCharaTransformInfo'):
                    out['forms'][k.rsplit(':', 1)[0]] = struct.unpack('>I', v)[0]
    out['hidden'] = [x for x in out['hidden'] if x not in out['forms']]
    have = {a for a in motion_files.animations(g)}
    for name, path in motion_files.motions_of(folder):
        for node, (kind, keys, last) in visibility.read(open(path, 'rb').read()).items():
            keys = [[round(f, 3), round(v, 5)] for f, v in keys]
            if kind == 0 and node in nodes:
                if name in have:
                    out['motions'].setdefault(name, {})[node] = keys
            elif kind and name in have:
                out['fov'][name] = keys or [[0, round(last, 5)]]
    scene = {}
    for name, b in scene_motions(n[:3]):
        keys = {node: [[round(f, 3), round(v, 5)] for f, v in k]
                for node, (kind, k, last) in visibility.read(b).items() if kind == 0 and node in nodes}
        if scene.setdefault(name, keys) != keys:
            print(n, 'two cuts named', name, 'show different parts: the first one is used')
        if keys:
            out['motions'].setdefault(name, keys)
    json.dump(out, open(os.path.join(settings.FIGHTERS, n, 'parts.json'), 'w'), separators=(',', ':'))
    print(n, 'forms', out['forms'], 'hidden', [x.split('|')[-1] for x in out['hidden']], 'motions',
            len(out['motions']), 'cameras', len(out['fov']))
