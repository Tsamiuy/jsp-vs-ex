"""python export_effects.py [shared] [NNN ...]: effects as OUT/effects/<set>/<effect>.json with their textures
effects/<set>/tex/NNN.dds.
Default: all. set = shared (the 65 effects all fighters use) or a fighter's number (distinctive_*, burning, attack,
skill). Read by live/live_fx.gd; what the numbers of a part do is in live/effect.gd and live/fx_eval.gd."""
import json, math, os, re, sys
import jsarc, efd, settings
sys.path.insert(0, settings.SPINDLE)
from spindle.formats.jstars import srd


def flight(b, p, e):
    """How a picture of kind 5 or 6 flies, 0 for all others: its direction (side, up, ahead), how far that may differ by
    chance to each side, speed in m a step and more of it by chance, what the speed gains a step and more by chance, and
    the pull in the world's axes, m a step for each step (the part's track 10). 30 steps a second."""
    if b[e + 9] not in (5, 6):
        return 0
    q = efd.at_fixed(b, p, 0x2B0) + 0x30
    pull = [efd.f32(b, q + 4 * i) for i in range(4)]
    long = math.sqrt(sum(x * x for x in pull[:3]))
    v = [efd.f32(b, e + o) for o in range(0x60, 0x88, 4)] + [x / long * pull[3] if long else 0.0 for x in pull[:3]]
    return v if any(v) else 0


def one(b):
    layers = []
    for at, size in efd.layers(b):
        L = {'number': b[at + 10], 'endless': b[at + 9], 'duration': efd.f32(b, at + 0x10),
                'scale': efd.f32(b, at + 0x20),
                'ended_by': b[at + 11] if b[at + 9] else -1, 'parts': []}
        for p, _ in efd.parts(b, at, size):
            s, e = efd.at_fixed(b, p, 0x190), efd.at_fixed(b, p, 0x310)
            f = lambda o: efd.f32(b, o)
            t = efd.tracks(b, p)
            for k in t['texture']:
                k['value'] = (k['value'][0] & 255, k['value'][0] >> 8) + k['value'][1:]
            L['parts'].append({'kind': efd.u32(b, p), 'flags': b[e + 9], 'bb': b[e + 10], 'plane': b[e + 11],
                    'anchor': b[e + 12], 'front': b[e + 14], 'shape': b[s + 0x54] if b[p + 4] else -1,
                    'delay': f(p + 0x24), 'life': f(p + 0x2C), 'part_in': f(p + 0x34), 'part_out': f(p + 0x38),
                    # how long a part stays as it is after its layer has ended, before it goes out
                    **({'linger': f(p + 0x28)} if f(p + 0x28) > 0 else {}),
                    # pictures of kind 2 have no life of their own, whatever the file says: the game sets it to 0,
                    # and they stay until the part ends
                    'lives': [0.0 if b[e + 9] == 2 and o < 0x30 else efd.f32(b, e + o) for o in (0x28, 0x2C, 0x30, 0x34)],
                    # but a flat one is drawn as a ribbon along the way its place has gone, and its points stay for
                    # the life in the file
                    **({'ribbon': efd.f32(b, e + 0x28)} if b[e + 9] == 2 and not b[p + 4] else {}),
                    # and a second strip across the first only with this bit
                    **({'crossed': 1} if b[e + 9] == 2 and not b[p + 4] and efd.u32(b, s + 0x40) & 1 else {}),
                    'every': efd.f32(b, e + 0x20),
                    # how long a new picture waits before it is shown: always, and up to so much more by chance
                    'wait': efd.f32(b, e + 0x18), 'late': efd.f32(b, e + 0x1C),
                    'every_more': efd.f32(b, e + 0x24), 'to': efd.u32(b, e + 4),
                    'swell': efd.f32(b, e + 0x38), 'shrink': efd.f32(b, e + 0x3C),
                    'flight': flight(b, p, e),
                    # where a picture is born, away from the effect's place: side, up, ahead, and then how far it may lie
                    # from there by chance to each side
                    'born': [efd.f32(b, e + o) for o in range(0x48, 0x60, 4)]
                            if any(b[e + 0x48:e + 0x60]) else 0,
                    # where a picture is held if 'anchor' is 3: side and down, in halves of its own lengths
                    'pivot': (efd.f32(b, e + 0x88), efd.f32(b, e + 0x8C)) if b[e + 12] == 3 else 0,
                    'grid': (int(f(s + 0x14)), int(f(s + 0x18))), 'distance': (f(s + 0x2C), f(s + 0x30)),
                    'unit': (f(p + 0x3C) * 0.1, f(p + 0x40) * 0.1),
                    'angles': (f(s + 0x1C), f(s + 0x20), f(s + 0x24), f(s + 0x28)),
                    'attach': (b[p + 5], b[p + 8], b[p + 9], f(p + 0x14)),
                    # a 3D shape as long as the way from the effect's place to its second one
                    **({'stretch': 1} if efd.u32(b, s + 0x50) == 1 and b[p + 4] else {}),
                    # a beam from body point to body point instead of from the effect's place to its second one
                    'ends': efd.u32(b, s) >> 4 & 1, 'frame': b[p + 6], 'facing': efd.u32(b, e),
                    # way 8: the two body points it is taken from; how much of the fighter's own step a picture is left
                    # behind (kind bits 0x200 and 0x400)
                    'points': (b[p + 10], b[p + 11]), 'trail': f(p + 0x1C) if efd.u32(b, p) & 0x600 else 0.0,
                    'blend': b[e + 8], 'count': (efd.u32(b, e + 16), efd.u32(b, e + 20)), 'tracks': t})
        layers.append(L)
    return layers


def drift(b):
    """how far the picture on a 3D shape wanders in a second (u, v): block $ANM, its end value (v first) over its number
    of 1/60 s"""
    for tag, d, _ in srd.blocks(b):
        if tag == '$ANM' and len(d) > 0x67 and d[0x4C] == 3 and d[0x64] == 4 and efd.f32(d, 0x34) > 0:
            return [efd.f32(d, o) * 60 / efd.f32(d, 0x34) for o in (0x44, 0x40)]


def film(b):
    """pictures a second of a 3D shape that shows several in turn: block $ANM, its last picture over its number of
    1/60 s"""
    for tag, d, _ in srd.blocks(b):
        if tag == '$ANM' and len(d) > 0x4C and d[0x4C] == 2 and efd.f32(d, 0x34) > 0:
            return efd.f32(d, 0x44) * 60 / efd.f32(d, 0x34)
    return 0


def run(who):
    if who == 'shared':
        m, v, i = (jsarc.Cpk('battle').files('battle/resident/battle_resident_ALL_%s.pak' % x) for x in 'mvi')
    elif who >= '200':
        # Supports
        m, v, i = (
                jsarc.Cpk('character').files('character/battle_character_assist/%s/battle_character_assist_%s_%s.pak'
                % (who, who, x)) for x in 'mvi')
    else:
        m, v, i = (jsarc.Cpk('character').files('character/battle_character/battle_character_%s_%s.pak' % (who, x))
                for x in 'mvi')
    key = lambda n: n.split('/')[-1].split('_PS')[0]
    I = {key(n): b for n, b in i if '_m0' in n}
    VS = {key(n): b for n, b in v if '_m0' in n}
    shapes = 0
    out = settings.OUT + '/effects/' + who
    os.makedirs(out + '/tex', exist_ok=True)
    V = {n.split('/')[-1].split('_share')[0]: b for n, b in v if 'share' in n and 'ef_' in n}
    fx = tex = 0
    used = set()
    wander = {}
    films = {}
    files = {}
    for n, b in m:
        last = n.split('/')[-1]
        if '_share' in last and len(b) > 300 and last.split('_share')[0] in V:
            M = srd.Model(b, b'', V[last.split('_share')[0]])
            for t in M.textures:
                g = re.search(r'(?i)tex(\d+)', t)
                if g:
                    open('%s/tex/%s.dds' % (out, g[1]), 'wb').write(M.dds(t))
                    tex += 1
        elif re.search(r'_m0\d$', key(n)) and len(b) > 100 and 'ef_' in n:
            # a 3D shape: positions, UVs, triangles and its colour picture
            M = srd.Model(b, I.get(key(n), b''), VS.get(key(n), b''))
            wander[key(n)] = drift(b)
            d = M.vertices[M.meshes[0]['vertices']]
            k = key(n)
            col = next((t for t in M.textures if '_n_tex' not in t and 'ramp' not in t.lower()
                    and not t.lower().startswith('rs_')), None)
            if col:
                open('%s/tex/%s.dds' % (out, k), 'wb').write(M.dds(col))
                g = re.fullmatch(r'(.+\.)\d{5}(\.\w+)', col)
                turn = sorted(t for t in M.textures if g and re.fullmatch(re.escape(g[1]) + r'\d{5}'
                        + re.escape(g[2]), t))
                if len(turn) > 1 and film(b) > 0:
                    films[k] = (len(turn), film(b))
                    for j, t in enumerate(turn):
                        open('%s/tex/%s_%02d.dds' % (out, k, j), 'wb').write(M.dds(t))
            # one shape (skill_011_09_m03) has points without a place in the game's own file: their triangles never
            # show, and JSON has no such numbers
            here = [all(map(math.isfinite, x)) for x in d['positions']]
            json.dump({'positions': [x if ok else (0.0, 0.0, 0.0) for x, ok in zip(d['positions'], here)],
                    'uvs': d.get('uvs'), 'triangles': [x for x in d['faces'] if all(here[q] for q in x)],
                    'keys': sorted(d),
                    'texture': col}, open('%s/%s.shape.json' % (out, k), 'w'))
            shapes += 1
        elif b[:7] == b'EEDX203':
            L = one(b)
            fx += 1
            files[last.split('_PS3')[0]] = {'name': last.split('_PS3')[0], 'set': who, 'scale': efd.f32(b, 0x18),
                    'layers': L}
            used |= {p['tracks']['texture'][0]['value'][0] for l in L for p in l['parts']}
    for n, x in files.items():   # after the shapes, which come in between
        for l in x['layers']:
            for p in l['parts']:
                w = wander.get('%s_m%02d' % (n, p['shape'])) if p['shape'] >= 0 else None
                if w:
                    p['drift'] = w
                w = films.get('%s_m%02d' % (n, p['shape'])) if p['shape'] >= 0 else None
                if w:
                    p['film'] = w
        json.dump(x, open('%s/%s.json' % (out, n), 'w'))
    have = {int(f[:3]) for f in os.listdir(out + '/tex') if f[:3].isdigit()}
    print(who, fx, 'effects', tex, 'textures', shapes, 'shapes; used but not there:', sorted(used - have))


for w in sys.argv[1:] or ['shared'] + settings.FIGHTER_NUMBERS + settings.SUPPORT_NUMBERS:
    try:
        run(w)
    except KeyError as e:
        print(w, 'not in the game files', e)
