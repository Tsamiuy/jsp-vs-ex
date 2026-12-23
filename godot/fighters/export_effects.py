"""python export_effects.py [shared] [NNN ...]: effects as OUT/effects/<set>/<effect>.json with their textures effects/<set>/tex/NNN.dds.
Default: all. set = shared (the 65 effects all fighters use) or a fighter's number (distinctive_*, burning, attack, skill). Read by live/live_fx.gd."""
import json, os, re, sys
import jsarc, efd, settings
sys.path.insert(0, settings.SPINDLE)
from spindle.formats.jstars import srd

def one(b):
    layers = []
    for at, size in efd.layers(b):
        L = {'number': b[at + 10], 'endless': b[at + 9], 'duration': efd.f32(b, at + 0x10), 'scale': efd.f32(b, at + 0x20), 'upright': b[at + 11] & 1, 'parts': []}
        for p, _ in efd.parts(b, at, size):
            s, e = efd.at_fixed(b, p, 0x190), efd.at_fixed(b, p, 0x310); f = lambda o: efd.f32(b, o); t = efd.tracks(b, p)
            for k in t['texture']: k['value'] = (k['value'][0] & 255, k['value'][0] >> 8) + k['value'][1:]
            L['parts'].append({'kind': efd.u32(b, p), 'flags': b[e + 9], 'bb': b[e + 10], 'plane': b[e + 11], 'anchor': b[e + 12], 'front': b[e + 14], 'shape': b[s + 0x54] if b[p + 4] else -1, 'delay': f(p + 0x24), 'life': f(p + 0x2C), 'part_in': f(p + 0x34), 'part_out': f(p + 0x38), 'lives': [efd.f32(b, e + o) for o in (0x28, 0x2C, 0x30, 0x34)], 'every': efd.f32(b, e + 0x20), 'every_more': efd.f32(b, e + 0x24), 'late': efd.f32(b, e + 0x1C), 'to': efd.u32(b, e + 4), 'grow': efd.f32(b, e + 0x3C), 'throw': [efd.f32(b, e + o) for o in range(0x68, 0x80, 4)] if efd.u32(b, e + 0x68) else 0, 
                'grid': (int(f(s + 0x14)), int(f(s + 0x18))), 'distance': (f(s + 0x2C), f(s + 0x30)), 'unit': (f(p + 0x3C) * 0.1, f(p + 0x40) * 0.1), 'angles': (f(s + 0x1C), f(s + 0x20), f(s + 0x24), f(s + 0x28)),
                'attach': (b[p + 5], b[p + 8], b[p + 9], f(p + 0x14)), 'frame': b[p + 6], 'facing': efd.u32(b, e), 'blend': b[e + 8], 'count': (efd.u32(b, e + 16), efd.u32(b, e + 20)), 'tracks': t})
        layers.append(L)
    return layers

def run(who):
    if who == 'shared': m, v, i = (jsarc.Cpk('battle').files('battle/resident/battle_resident_ALL_%s.pak' % x) for x in 'mvi')
    elif who >= '200': m, v, i = (jsarc.Cpk('character').files('character/battle_character_assist/%s/battle_character_assist_%s_%s.pak' % (who, who, x)) for x in 'mvi')     # Supports
    else: m, v, i = (jsarc.Cpk('character').files('character/battle_character/battle_character_%s_%s.pak' % (who, x)) for x in 'mvi')
    key = lambda n: n.split('/')[-1].split('_PS')[0]; I = {key(n): b for n, b in i if '_m0' in n}; VS = {key(n): b for n, b in v if '_m0' in n}; shapes = 0
    out = settings.OUT + '/effects/' + who; os.makedirs(out + '/tex', exist_ok=True); V = {n.split('/')[-1].split('_share')[0]: b for n, b in v if 'share' in n and 'ef_' in n}; fx = tex = 0; used = set()
    for n, b in m:
        last = n.split('/')[-1]
        if '_share' in last and len(b) > 300 and last.split('_share')[0] in V:
            M = srd.Model(b, b'', V[last.split('_share')[0]])
            for t in M.textures:
                g = re.search(r'(?i)tex(\d+)', t)
                if g: open('%s/tex/%s.dds' % (out, g[1]), 'wb').write(M.dds(t)); tex += 1
        elif re.search(r'_m0\d$', key(n)) and len(b) > 100 and 'ef_' in n:      # a 3D shape: positions, UVs, triangles and its colour picture
            M = srd.Model(b, I.get(key(n), b''), VS.get(key(n), b'')); d = M.vertices[M.meshes[0]['vertices']]; k = key(n)
            col = next((t for t in M.textures if '_n_tex' not in t and 'ramp' not in t.lower() and not t.lower().startswith('rs_')), None)
            if col: open('%s/tex/%s.dds' % (out, k), 'wb').write(M.dds(col))
            json.dump({'positions': d['positions'], 'uvs': d.get('uvs'), 'triangles': d['faces'], 'keys': sorted(d), 'texture': col}, open('%s/%s.shape.json' % (out, k), 'w')); shapes += 1
        elif b[:7] == b'EEDX203':
            L = one(b); fx += 1; json.dump({'name': last.split('_PS3')[0], 'set': who, 'scale': efd.f32(b, 0x18), 'layers': L}, open('%s/%s.json' % (out, last.split('_PS3')[0]), 'w'))
            used |= {p['tracks']['texture'][0]['value'][0] for l in L for p in l['parts']}
    have = {int(f[:3]) for f in os.listdir(out + '/tex') if f[:3].isdigit()}
    print(who, fx, 'effects', tex, 'textures', shapes, 'shapes; used but not there:', sorted(used - have))

for w in sys.argv[1:] or ['shared'] + settings.FIGHTER_NUMBERS + settings.SUPPORT_NUMBERS:
    try: run(w)
    except KeyError as e: print(w, 'not in the game files', e)
