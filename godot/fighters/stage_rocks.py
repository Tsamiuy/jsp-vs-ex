"""The rocks and craters a hard hit throws up (every stage has its own four or five: mapNN_knock_*), after the stages are built.
    python stage_rocks.py [NN ...]      stages 00 to 11, default all that are unpacked; 02p = only the breaking parts of
                                        that stage's smaller version for 2 Players, which 02 makes too
Starts from data/stages/stageNN (textures and programs of the stage) and data/stages/mapNN (all its files). Writes
live/rocks/<name>/ as stage_to_godot.py does for a stage (scene.json, geometry.bin, textures, shaders) and moves.bin in it:
for every piece in the order of scene.json's meshes, for every frame (60 a second) 12 floats: x, y, z axis and place.
A piece's keys are its whole place and turn: its own matrix in the model file counts only while a kind of key is missing.

The breaking parts of the stage (walls, roofs, trees: mapNN_scatter_*) are made the same way, one folder for every pair of
model and motion in the stage's table mapNN_param_sct.eop, and live/rocks/mapNN_pieces.json: the folder of each entry of
that table, null for the small debris without a motion of its own (the game throws it by a simple rule of falling).

2 Players plays on a smaller stage with a table, models and motions of its own: live/rocks/mapNNp_scatter_* and
mapNNp_pieces.json, used where that stage is shown (live/stageNNp). live/rocks/mapNN_two.json says how its numbers fit the
full stage, which is shown where the smaller one is not converted, see two_players()."""
import glob, hashlib, json, os, shutil, struct, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import san, settings, stage_to_godot as conv, stage_tree   # noqa: E402


def between(keys, f, turn=False):
    if f <= keys[0][0]:
        return keys[0][1]
    for (a, u), (b, v) in zip(keys, keys[1:]):
        if a <= f <= b:
            t = (f - a) / (b - a) if b > a else 0.0
            if turn and sum(x * y for x, y in zip(u, v)) < 0:
                v = [-x for x in v]
            r = [x + (y - x) * t for x, y in zip(u, v)]
            n = sum(x * x for x in r) ** 0.5 if turn else 1.0
            return [x / n for x in r]
    return keys[-1][1]


def axes(q):
    x, y, z, w = q
    return [[1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)],
            [2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)],
            [2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)]]


def times(a, b):
    return [sum(a[4 * i + k] * b[4 * k + j] for k in range(4)) for i in range(4) for j in range(4)]


def turn_only(m):
    """the three axes of a matrix without its size: keys of size stand for the whole size. One axis may be flat (stage
    07's pillars of light lie flat until their motion lifts them)"""
    r = []
    for i in range(3):
        n = sum(v * v for v in m[4 * i:4 * i + 3]) ** 0.5
        r.append([v / n for v in m[4 * i:4 * i + 3]] if n > 1e-6 else None)
    for i in range(3):
        a, b = r[(i + 1) % 3], r[(i + 2) % 3]
        if r[i] is None and a and b:
            r[i] = [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
    return [v or [0.0, 0.0, 0.0] for v in r]


def local(node, keys, f):
    m = list(node['matrix'])
    if 'rotation' in keys or 'scale' in keys:
        size = between(keys['scale'], f) if 'scale' in keys else [1.0, 1.0, 1.0]
        r = axes(between(keys['rotation'], f, True)) if 'rotation' in keys else turn_only(m) if 'scale' in keys else [
                m[0:3], m[4:7], m[8:11]]
        for i in range(3):
            m[4 * i:4 * i + 3] = [v * size[i] for v in r[i]]
    if 'translation' in keys:
        m[12:15] = between(keys['translation'], f)
    return m


def motion_file(folder, name):
    for n in (name + '_anim', name, name.replace('knock_', '')):
        p = os.path.join(folder, n + '.san')
        if os.path.isfile(p) and os.path.getsize(p):
            return p
    return None


FIXED = 'greaterThanEqual((((vec4(0.0))).xxxx)'


def fading(out):
    """The game thins its rocks out in dots: their programs drop a dot when BINARYFADETHRESHOLD reaches the value of a
    small dot picture. The converter writes that number as a fixed 0; here it becomes "gone", set for each piece while
    the scene runs (stage_rocks.gd). The changed text gets a new name, as a stage may use the old one. Returns how many
    texts can do it. Also for sets converted earlier."""
    path = os.path.join(out, 'scene.json')
    with open(path) as f:
        scene = json.load(f)
    done = 0
    for entry in scene['shader_files'].values():
        old = os.path.join(out, entry[0])
        with open(old) as f:
            text = f.read()
        if FIXED in text:
            text = text.replace(FIXED, 'greaterThanEqual(vec4(gone)')
            text = text.replace('\nuniform ', '\ninstance uniform float gone = 0.0;\nuniform ', 1)
            entry[0] = 'shaders/%s.gdshader' % hashlib.md5(text.encode()).hexdigest()[:12]
            with open(os.path.join(out, entry[0]), 'w') as f:
                f.write(text)
        done += 'uniform float gone' in text
    with open(path + '.part', 'w') as f:
        json.dump(scene, f, indent=1)
    os.replace(path + '.part', path)
    return done


def names(path):
    """a list file of the stage: how many, then from byte 16 on 32 bytes for each name"""
    with open(path, 'rb') as f:
        b = f.read()
    return [b[i:i + 32].split(b'\0')[0].decode('ascii')
            for i in range(16, 16 + 32 * struct.unpack_from('>I', b, 0)[0], 32)]


def stem_of(nn):
    """how the game's files of a stage begin: map02, map02_2p for its smaller version 02p"""
    return 'map' + nn.replace('p', '_2p')


def pieces(maps, nn):
    """the table of breaking parts, 0xC0 bytes each from byte 16 on: + 0x40 model, + 0x44 motion (-1 = none), both places in
    lists of their own. Returns model, motion, folder for each entry"""
    stem = stem_of(nn)
    return table_of(os.path.join(maps, stem, stem + '_param_m', stem + '_param_sct'))


def table_of(param):
    if not os.path.isfile(param + '.eop'):
        return []
    with open(param + '.eop', 'rb') as f:
        b = f.read()
    models, motions = names(param + '_mdl_list.ml'), names(param + '_anm_list.al')
    pairs = [struct.unpack_from('>2i', b, 16 + 0xC0 * i + 0x40) for i in range(struct.unpack_from('>I', b, 0)[0])]
    r = []
    for m, a in pairs:
        if not 0 <= m < len(models) or a >= len(motions):
            raise ValueError('%s.eop names a model or motion that is not in its lists' % os.path.basename(param))
        if a < 0:
            r.append((models[m], None, None))
            continue
        more = len({y for x, y in pairs if x == m}) > 1   # a model with several motions
        r.append((models[m], motions[a], models[m] + ('+' + motions[a] if more else '')))
    return r


# breakable pieces with another name in the 2 Players stage: that name, the pieces of the full stage
OTHER_NAMES = {
    '02': {'mo4_id2927': ['mo_id2927_before'], 'mo4_after': ['mo_id2927_after1'], 'st4_id2927': ['st_id2927_before1'],
           'st4_after': ['st_id2927_after'], 'st5_sfter': ['st5_after']},
    '05': {'hisa_ID758L|bk3': ['hisa_ID758L']},
    '08': {'nmaD_bbbb': ['nmaD_058|nmaD_b1']},
    '11': {'A|af': ['A_brig0|af', 'A_brig1|af']},
}


def breakable(files):
    """The breakable pieces in these models: name by number, and what stage_tree.Pieces knows of them"""
    all_of, known = {}, stage_tree.Pieces()
    for path in files:
        with open(path, 'rb') as f:
            b = f.read()
        if b'OpMapBreakObject' not in b:
            continue
        blocks = list(conv.srd.blocks(b))
        known.add(blocks)
        for tag, d, sub in blocks:
            raw = stage_tree.attributes(sub).get('OpMapBreakObject') if tag == '$TRE' else None
            for ln in filter(None, stage_tree.break_links(raw, struct.unpack('>H', d[6:8])[0]) if raw else ()):
                name = stage_tree.cstr(stage_tree.rsi_data(sub), ln[2])
                all_of[stage_tree.name_hash(name)] = name
    return all_of, known


def two_players(maps, nn):
    """How the numbers of the 2 Players stage fit the full stage, which is the one shown:
    parts   for each entry of its table of breaking parts the entry of the full one (-1 = none)
    names   number of a piece with another name there -> numbers in the full stage
    full    numbers only the full stage has: none of them in a match = it is the smaller stage
    follow  [piece, causes]: a piece only the full stage has, which goes with the first of the causes. Remains only the
            full stage has stay hidden: a house falls at one hit in the smaller stage, without the ruins in between
    Returns that and the names without a partner, or None without a 2 Players stage"""
    small = os.path.join(maps, 'map' + nn, 'map%s_2p' % nn)
    tables = glob.glob(os.path.join(glob.escape(small), '*_param_sct.eop'))
    if not tables:
        return None
    full = pieces(maps, nn)
    bare = lambda name: name and name.replace('_2p', '').replace('_anim', '')
    parts, taken = [], set()
    for model, motion, _ in table_of(tables[0][:-4]):
        fits = [i for i, x in enumerate(full) if x[0] == bare(model)]
        fits = [i for i in fits if bare(full[i][1]) == bare(motion)] or fits   # some motions have another name there
        parts.append(next((i for i in fits if i not in taken), fits[0] if fits else -1))
        taken.add(parts[-1])
    own = os.path.join(maps, 'map' + nn, 'map%s_m' % nn)
    here, known = breakable(sorted(glob.glob(os.path.join(glob.escape(own), '*.srd'))))
    there, _ = breakable(sorted(glob.glob(os.path.join(glob.escape(small), '*.srd'))))
    number = stage_tree.name_hash
    names = {number(k): [number(x) for x in v] for k, v in OTHER_NAMES.get(nn, {}).items()}
    if not set(names) <= set(there) or not {x for v in names.values() for x in v} <= set(here):
        raise ValueError('stage %s: a name in OTHER_NAMES is in neither stage' % nn)
    shared = {k: k for k in there if k in here}
    shared.update({x: k for k, v in names.items() for x in v})   # number in the full stage -> in the smaller one
    alone = sorted(set(here) - set(shared))
    goes, more = {k: {v} for k, v in shared.items() if not known.hidden(k)}, True
    while more:   # what goes can set off the next one, the ruins too
        more = False
        for k in alone:
            causes = set().union(*(goes[h] for h in known.causes[k] if h in goes))
            if not causes <= goes.get(k, set()):
                goes[k], more = causes, True
    follow = [[k, sorted(goes[k])] for k in alone if k in goes and not known.hidden(k)]
    lost = [there[k] for k in there if k not in here and k not in names]
    return {'parts': parts, 'names': {str(k): v for k, v in names.items()}, 'full': alone, 'follow': follow}, lost


def set_off(maps, nn):
    """what the stage itself sets off beside its rocks (stage 07: pillars of light while its sky is another one), from
    the table mapNN_param_em.eop: 0x70 bytes each from byte 16 on: the name, + 0x40 model, + 0x44 motion.
    Returns name, model, motion for each"""
    param = os.path.join(maps, 'map' + nn, 'map%s_param_m' % nn, 'map%s_param_em' % nn)
    if not os.path.isfile(param + '.eop'):
        return []
    with open(param + '.eop', 'rb') as f:
        b = f.read()
    r = []
    for i in range(struct.unpack_from('>I', b, 0)[0]):
        name = b[16 + 0x70 * i:48 + 0x70 * i].split(b'\0')[0].decode('ascii')
        m, a = struct.unpack_from('>2i', b, 16 + 0x70 * i + 0x40)
        if 'knock' not in name and a >= 0:
            r.append((name, names(param + '_mdl_list.ml')[m], names(param + '_anm_list.al')[a]))
    return r


NO_MOTION = 'no motion file'


def one(maps, nn, name, out, motion=None):
    stem = stem_of(nn)
    stage = os.path.join(maps, 'stage' + nn)
    own = os.path.join(maps, stem)
    files = lambda k: os.path.join(own, '%s_%s' % (stem, k))
    moves = motion_file(files('m'), motion or name)
    if moves is None:
        return NO_MOTION
    work = tempfile.mkdtemp()
    try:   # the converter takes a stage: a folder in which this model stands in for it
        src = os.path.join(work, 'src')
        shutil.copytree(stage, src)
        shutil.copy(os.path.join(files('m'), name + '.srd'), os.path.join(src, stem + '.srd'))
        shutil.copy(os.path.join(files('v'), name + '.srdv'), os.path.join(src, stem + '.srdv'))
        if os.path.isdir(files('param_m')):
            shutil.copytree(files('param_m'), os.path.join(work, stem, stem + '_param_m'))
        for k in 'mv':
            for p in glob.glob(os.path.join(glob.escape(files(k)), glob.escape(stem) + '_sea00.srd*')):
                os.makedirs(os.path.join(work, stem, '%s_%s' % (stem, k)), exist_ok=True)
                shutil.copy(p, os.path.join(work, stem, '%s_%s' % (stem, k)))
        # A new scene must never pick up the last conversion's motion.
        target = os.path.join(out, 'moves.bin')
        if os.path.isfile(target):
            os.remove(target)
        subprocess.run([sys.executable, os.path.join(HERE, 'stage_to_godot.py'), src, out], check=True,
                stdout=subprocess.DEVNULL)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    shutil.rmtree(os.path.join(out, 'effects'), ignore_errors=True)   # the stage's own fires: not part of this
    with open(os.path.join(files('m'), name + '.srd'), 'rb') as f:
        blob = f.read()
    nodes = next(stage_tree.tree(d, sub) for tag, d, sub in conv.srd.blocks(blob) if tag == '$TRE')
    with open(moves, 'rb') as f:
        motion = san.read(f.read())
    with open(os.path.join(out, 'scene.json')) as f:
        scene = json.load(f)
    holder = {mesh: i for i, n in enumerate(nodes) for mesh in n['meshes']}
    frames = int(motion['frames']) + 1
    b = bytearray()
    moved = []   # by keys of its own or of a node above it
    for n in nodes:
        moved.append(bool(motion['nodes'].get(n['name'])) or (n['parent'] is not None and moved[n['parent']]))
    still = [n['name'] for n, own in zip(nodes, moved) if n['meshes'] and not own]
    for mesh in scene['meshes']:
        for f in range(frames):
            i = holder[mesh['name']]
            m = None
            while i is not None:
                l = local(nodes[i], motion['nodes'].get(nodes[i]['name']) or {}, f)
                m = l if m is None else times(m, l)
                i = nodes[i]['parent']
            m = conv.mirror(m)
            b += struct.pack('<12f', *m[0:3], *m[4:7], *m[8:11], *m[12:15])
    if frames <= 0 or not scene['meshes'] or len(b) != 48 * frames * len(scene['meshes']):
        raise ValueError('No complete rock motion for ' + name)
    scene['move_frames'] = frames
    path = os.path.join(out, 'scene.json')
    with open(path + '.part', 'w') as f:
        json.dump(scene, f, indent=1)
    os.replace(path + '.part', path)
    with open(target + '.part', 'wb') as f:
        if f.write(b) != len(b):
            raise OSError('Short write for ' + target)
    os.replace(target + '.part', target)
    fading(out)
    return '%d pieces, %d frames%s' % (len(scene['meshes']), frames, ', without keys: %d' % len(still) if still else '')


def main():
    maps = os.path.join(settings.DATA, 'stages')
    there = [os.path.basename(p)[5:] for p in sorted(glob.glob(os.path.join(glob.escape(maps), 'stage[0-9][0-9]')))]
    if not there:
        sys.exit('no unpacked stages in %s: run build_stages.py of the stages part first' % maps)
    rocks = os.path.join(settings.LIVE, 'rocks')
    for nn in sys.argv[1:] or there:
        if nn.endswith('p'):
            breaking(maps, nn, rocks)
            continue
        folder = os.path.join(maps, 'map' + nn, 'map%s_m' % nn)
        for p in sorted(glob.glob(os.path.join(glob.escape(folder), 'map%s_knock_*.srd' % glob.escape(nn)))):
            name = os.path.basename(p)[:-4]
            print(name, one(maps, nn, name, os.path.join(rocks, name)), flush=True)
        for name, model, motion in set_off(maps, nn):
            if motion_file(folder, motion):
                name = 'map%s_%s00' % (nn, name)
                print(name, one(maps, nn, model, os.path.join(rocks, name), motion), flush=True)
        breaking(maps, nn, rocks)
        write_two(maps, nn, rocks)
        if os.path.isdir(os.path.join(maps, 'stage%sp' % nn)):
            breaking(maps, nn + 'p', rocks)


def breaking(maps, nn, rocks):
    """the breaking parts of a stage and their table"""
    stem = stem_of(nn)
    table = [(m, a, name and name.replace(stem, 'map' + nn)) for m, a, name in pieces(maps, nn)]
    without = set()   # no motion file: such a part must not show what an older conversion left in its folder
    for model, motion, name in sorted({x for x in table if x[2]}, key=lambda x: x[2]):
        said = one(maps, nn, model, os.path.join(rocks, name), motion)
        print(name, said, flush=True)
        if said == NO_MOTION:
            without.add(name)
    if table:
        path = os.path.join(rocks, 'map%s_pieces.json' % nn)
        with open(path + '.part', 'w') as f:
            json.dump([None if x[2] in without else x[2] for x in table], f, indent=1)
        os.replace(path + '.part', path)


def write_two(maps, nn, rocks):
    two = two_players(maps, nn)
    if two is None:
        print('stage', nn, 'has no unpacked 2 Players files: run unpack_stage.py again')
        return
    path = os.path.join(rocks, 'map%s_two.json' % nn)
    os.makedirs(rocks, exist_ok=True)
    with open(path + '.part', 'w') as f:
        json.dump(two[0], f)
    os.replace(path + '.part', path)
    print(
            'stage %s, 2 Players: %d breaking parts (%d without partner), %d other names, %d pieces follow, without partner: %s'
            % (nn, len(two[0]['parts']), two[0]['parts'].count(-1), len(two[0]['names']), len(two[0]['follow']),
            ' '.join(two[1]) or 'none'), flush=True)


if __name__ == '__main__':
    main()
