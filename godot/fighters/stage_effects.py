# The fire, smoke and lights a J-Stars stage places (attribute OpEffect of its nodes) -> OUT/effects/effects.json and
# OUT/effects/NNN.dds, read by live/stage_fx.gd. Game data: the output stays on this PC.
#
#   python stage_effects.py STAGE_NUMBER OUT_FOLDER [--variant 2p]        (stage_to_godot.py calls run() itself)
#
# OpEffect: 7 words per node (6 in some files): on, effect number, layer number, scale, speed, seconds it has run
# already (likely: it is 4.0 on the chimneys, whose smoke lives up to 4 s), link (-1 = none; use unknown).
# A node without an effect has 0 0 -1 0 1.0 0 -1.
# --variant 2p reads the files of another version of the stage (mapNN_2p); the converter itself never uses it.
# Effect number -> file: op_b_composition_table, 16 bytes of header, then 8 bytes per effect; the low byte of the first
# two is the place among the op_ef_b_resident files of the archive (use of the high byte unknown). The layer is found by
# its own number (+0x0A), not by its position.
import json, os, re, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import efd, jsarc, settings, stage_motion, stage_tree
sys.path.insert(0, settings.SPINDLE)
from spindle.formats.jstars import srd

EMPTY = (0, 0, 0xFFFFFFFF, 0, 0x3F800000, 0)
fl = lambda u: struct.unpack('>f', struct.pack('>I', u))[0]
mul = lambda a, b: [sum(a[4 * i + k] * b[4 * k + j] for k in range(4)) for i in range(4) for j in range(4)]


def mirror(q):
    """as in stage_to_godot.py: the game's X points the other way"""
    return [v * (-1 if (i % 4 == 0) != (i // 4 == 0) else 1) for i, v in enumerate(q)]


def trees(b, pieces, more=b''):
    """the node lists of a file, each node with its place in the file's space ('world', and
    'steps' for stage_motion.py) and its effect, if it has one"""
    moving = stage_motion.tracks(b, more)
    for tag, d, sub in srd.blocks(b):
        if tag == '$TRE' and sub[:4] == b'$RSI':
            nodes = stage_tree.tree(d, sub, pieces)
            for nd in nodes:
                nd['world'] = list(nd['matrix']) if nd['parent'] is None else mul(nd['matrix'],
                        nodes[nd['parent']]['world'])
                nd['steps'] = [(nd['matrix'], moving.get(nd['name']))] + (
                        nodes[nd['parent']]['steps'] if nd['parent'] is not None else [])
            raw = stage_tree.attributes(sub).get('OpEffect') or b''
            w = len(raw) // 4 // len(nodes)
            u = struct.unpack('>%dI' % (len(raw) // 4), raw) if w in (6, 7) else ()
            for i, nd in enumerate(nodes):
                e = u[w * i:w * i + w]
                nd['effect'] = e if e and e[:6] != EMPTY else None
            yield nodes


def placed(stage, variant=''):
    """[{number, layer, scale, speed, ran, matrix}] of one stage; the ones on placed objects once per place. Those that
    ride on something that moves have a chain too. Second: the table of the moves, see stage_motion.py"""
    cpk = jsarc.Cpk('map')
    stem = 'map%02d%s' % (stage, '_' + variant if variant else '')
    F = {}
    for part in ('m', 'param_m'):
        F.update(cpk.files('map/battle_map/%s_%s.pak' % (stem, part)))
    want = stage_tree.name_hash(stem + '_locator_obj')
    spots, out, pieces, motion = {}, [], stage_tree.Pieces(), stage_motion.Moves()
    for name in (stem + '.srd', stem + '_locator_obj.srd'):
        pieces.add(srd.blocks(F.get(name, b'')))

    def add(nd, world, steps):
        e = nd['effect']
        out.append({'number': e[1], 'layer': e[2], 'scale': fl(e[3]), 'speed': fl(e[4]), 'ran': fl(e[5]),
                'matrix': [round(v, 5) for v in mirror(world)]})
        chain = motion.chain(steps)
        if chain:
            out[-1]['chain'] = chain
    for name in (stem + '.srd', stem + '_param_locator.srd'):
        for nodes in trees(F.get(name, b''), pieces):
            for nd in nodes:
                files, idx = nd['attr'].get('OpLocatorFileNameHash'), nd['attr'].get('OpLocatorModelIndex')
                if files and idx and files[0] == want:
                    spots.setdefault(idx[0], []).append((nd['world'], nd['steps']))
                if nd['effect'] and not nd.get('broken'):
                    add(nd, nd['world'], nd['steps'])
    for nodes in trees(F.get(stem + '_locator_obj.srd', b''), pieces, F.get(stem + '_locator_obj.san', b'')):
        for nd in nodes:
            if nd['effect'] and not nd.get('broken'):
                for w, steps in spots.get(nodes[0].get('object_index'), []):
                    add(nd, mul(nd['world'], w), nd['steps'] + steps)
    return out, motion.table


def part(b, p, grow):
    """One part of an effect as stage_fx.gd wants it; most fields are explained there. grow = the layer's scale
    (+0x20): picture sizes and push take it, other distances and speeds do not (the smoke of Inferno Crags fits only so).
    Not in that list: kind (0x800 = a light), free (hangs on no node), along (the picture points along its path), stands
    (its foot is at the place, not its middle), push (place of the part) and unit (size of the pictures; both times 0.1,
    as for the fighters' effects), delay (seconds before the part starts), cells, cell_mode, tex_time (columns and rows
    of the picture sheet, 3 = a random cell, seconds for one run through it), light and reach (colour and range of a
    light)."""
    e, t = efd.at_fixed(b, p, 0x310), efd.tracks(b, p)
    g = lambda *o: [round(efd.f32(b, e + x), 5) for x in o]
    keys = lambda n: [[round(k['time'], 4), [round(v, 4) for v in k['value']], [round(v, 4) for v in k['spread']]]
            for k in t[n]]
    tx = t['texture'][0]
    push = [[k[0], [round(v * 0.1, 5) for v in k[1]], [round(v * 0.1, 5) for v in k[2]]] for k in keys('track1')]
    return {'grow': grow, 'kind': efd.u32(b, p), 'free': int(not efd.u32(b, p + 4) & 0x400), 'push': push,
            'type': efd.u32(b, e), 'blend': b[e + 8] & 3, 'along': b[e + 11],
            'stands': efd.u32(b, e + 4) >> 5 & 1, 'delay': efd.f32(b, p + 0x24), 'unit': efd.f32(b, p + 0x3C) * 0.1,
            'per': efd.u32(b, e + 0x10), 'most': efd.u32(b, e + 0x14), 'every': g(0x20, 0x24), 'wait': g(0x18, 0x1C),
            'life': g(0x28, 0x2C), 'fade': g(0x30, 0x34), 'offset': g(0x48, 0x4C, 0x50), 'box': g(0x54, 0x58, 0x5C),
            'dir': g(0x60, 0x64, 0x68), 'dir_spread': g(0x6C, 0x70, 0x74), 'speed': g(0x78, 0x7C, 0x80),
            'texture': tx['value'][0] & 255, 'cells': [tx['value'][2], tx['value'][3]], 'cell_mode': tx['value'][1],
            'tex_time': round(tx['time'], 4), 'size': keys('size'), 'scale': keys('scale'), 'color': keys('color'),
            'rotation': keys('rotation'), 'velocity': keys('velocity'), 'light': keys('track9'),
            'reach': keys('track8')}


def run(stage, out, variant=''):
    """writes the effects of a stage; returns how many it places"""
    spots, moves = placed(stage, variant)
    folder = os.path.join(out, 'effects')
    if not spots:
        return 0
    os.makedirs(folder, exist_ok=True)
    m, v = (jsarc.Cpk('battle').files('battle/resident/battle_resident_ALL_%s.pak' % x) for x in 'mv')
    last = lambda n: n.split('/')[-1]
    files = [(last(n).split('_PS3')[0], b) for n, b in m if b[:7] == b'EEDX203' and 'op_ef_b_resident' in n]
    comp = next(b for n, b in m if last(n).startswith('op_b_composition_table'))
    layers, used = {}, set()
    for s in spots:
        which = struct.unpack('>H', comp[16 + 8 * s['number']:18 + 8 * s['number']])[0]
        name, b = files[which & 255]
        s['effect'] = '%s/%d' % (name, s['layer'])
        if s['effect'] not in layers:
            layers[s['effect']] = [part(b, p, efd.f32(b, at + 0x20)) for at, size in efd.layers(b)
                    if b[at + 10] == s['layer'] for p, _ in efd.parts(b, at, size)]
            used |= {q['texture'] for q in layers[s['effect']] if not q['kind'] & 0x800}
    V = {last(n).split('_share')[0]: b for n, b in v if 'share' in n and 'ef_' in n}
    for n, b in m:
        if '_share' in last(n) and len(b) > 300 and last(n).split('_share')[0] in V:
            M = srd.Model(b, b'', V[last(n).split('_share')[0]])
            for t in M.textures:
                g = re.search(r'tex(\d+)', t)
                if g and int(g[1]) in used:
                    open('%s/%s.dds' % (folder, g[1]), 'wb').write(M.dds(t))
    json.dump({'places': spots, 'moves': moves, 'layers': layers}, open(os.path.join(folder, 'effects.json'), 'w'))
    return len(spots)


if __name__ == '__main__':
    va = sys.argv[sys.argv.index('--variant') + 1] if '--variant' in sys.argv else ''
    print('stage', sys.argv[1], run(int(sys.argv[1]), sys.argv[2], va), 'effects placed')
