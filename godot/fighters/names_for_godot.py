"""python names_for_godot.py [NNN ...]: live/names/NNN.json for live_play.gd (NNN_1.json = the second form's own
model, NNN_ult.json = the model of the Ultimate Attack scene):
{model, bones, both_sides, no_cast, no_shade, packs}
bones  bone names in the game's own order
both_sides  the meshes the game draws from both sides; the others show their outside only
no_cast, no_shade  the meshes that throw no shadow, and those no shadow falls on
packs  the character's motion packs in the game's order: {count, support, names {motion number: name in the .glb},
       lengths {motion number: length in the game's motion time}}"""
import glob, json, os, re, struct, sys
import settings, stage_tree
sys.path.insert(0, settings.SPINDLE)
from spindle.formats.jstars import srd
X = settings.OUT
H = settings.LIVE + '/names'


def order(m):
    """bone names in the game's own order (the $SKL block)"""
    b = '%s/%s/%s_01p_PS3' % (settings.DATA, m[:3], m)
    rd = lambda e: open(b + e, 'rb').read() if os.path.isfile(b + e) else b''
    return [x['name'].split('|')[-1] for x in srd.Model(rd('.srd'), rd('.srdi'), rd('.srdv')).bones]


def mesh_rules(m):
    """both sides = byte 19 of the $MSH block; the shadow marks are attributes of the node that holds the mesh"""
    with open('%s/%s/%s_01p_PS3.srd' % (settings.DATA, m[:3], m), 'rb') as f:
        blocks = [(tag, d, sub) for tag, d, sub in srd.blocks(f.read()) if tag in ('$MSH', '$TRE')]
    nodes = [x for tag, d, sub in blocks if tag == '$TRE' for x in stage_tree.tree(d, sub)]
    marked = lambda what: sorted({mesh for x in nodes for mesh in x['meshes'] if x['attr'].get(what) == (0,)})
    return dict(both_sides=sorted(srd.resource_info(sub)[1] for tag, d, sub in blocks if tag == '$MSH' and d[19] == 1),
            no_cast=marked('OpbbShadowCaster'), no_shade=marked('OpbbShadowReceiver'))


os.makedirs(H, exist_ok=True)
for c in (sys.argv[1:] or sorted(f[:3] for f in os.listdir(X + '/motion_names'))):
    # 17 characters have a second form's own model, 14 a model of their Ultimate Attack scene
    for kind in ('', '_1', '_ult'):
        N = json.load(open(X + '/motion_names/%s.json' % c))
        f = ([g for g in sorted(glob.glob(glob.escape(settings.MODELS) + '/%s_*.glb' % glob.escape(c)))
                if (re.search(r'_(1|ult)$', g[:-4]) or [''])[0] == kind] or [None])[0]
        if not f:
            if not kind:
                print(c, 'no model')
            continue
        # the scene's model has no motions: the running game poses it
        if kind == '_ult':
            N = {}
        b = open(f, 'rb').read()
        j = json.loads(b[20:20 + struct.unpack_from('<I', b, 12)[0]])
        L = {a['name']: max(j['accessors'][s['input']]['max'][0] for s in a['samplers']) * 30
                for a in j.get('animations', [])}
        def name(w, n):
            p = 's%02d_' % int(w[1:].split('.')[0]) + n[4:] if w[0] == 's' else ''
            return p if p in L else n[4:]
        P = [dict(count=v['count'], support=w[0] == 's', names={k: name(w, n) for k, n in v['names'].items()},
                lengths={k: round(L[name(w, n)], 2) for k, n in v['names'].items() if name(w, n) in L})
                for w, v in N.items()]
        model = os.path.basename(f)[:-4]
        json.dump(dict(model=model, bones=order(model), **mesh_rules(model), packs=P),
                open(H + '/%s%s.json' % (c, kind), 'w'))
        print(c, [(p['count'], p['support'], len(p['lengths'])) for p in P])
