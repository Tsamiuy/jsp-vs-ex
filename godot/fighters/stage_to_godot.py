# J-Stars stage -> a folder Godot loads at run time: geometry, textures and Godot shaders made from the game's own
# RSX programs. Game data: the output stays on this PC.
#
#   python stage_to_godot.py STAGE_FOLDER OUT_FOLDER [--variant fu]
#
# STAGE_FOLDER (data/stages/stageNN, from unpack_stage.py) holds mapNN.srd, mapNN.srdv, mapNN_texture.srd/.srdv and
# mapNN_shader.srd. The folder mapNN beside it holds the other files of the stage: places, lights, placed objects,
# light maps, the sea. The light values come from stage_look.json (stage_look.py) in the output folder of settings.json,
# not in OUT_FOLDER; without it the stage has no fog, water, rays or glow.
# Writes OUT/scene.json, OUT/geometry.bin (little-endian float32 / uint32), OUT/textures/*.dds, OUT/shaders/*.gdshader
# (materials with the same program share a file, shaders/names.txt lists which), OUT/effects/, OUT/report.txt.
#
# The game has several programs per material, told apart by the end of their name. Used here: "fu", and "us", which also
# reads the sun's shadow maps (for meshes marked as shadow receivers). --variant picks another one in place of "fu".
# fighter_to_godot.py uses the functions of this file too, parts.py only the reader (srd) it loads.
import glob, json, os, re, shutil, struct, subprocess, sys, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import importlib.util
import settings
spec = importlib.util.spec_from_file_location('srd',
        os.path.join(settings.SPINDLE, 'spindle', 'formats', 'jstars', 'srd.py'))
srd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(srd)
import shader_conv as sc
import math
import stage_tree
import stage_effects
import stage_motion
import stage_layers
import look_params

FPDEC = os.path.join(settings.TOOLS, 'fpdec.exe')
VPDEC = os.path.join(settings.TOOLS, 'vpdec.exe')
# A fragment program carries its constants inside its code. Before decompiling, component c of constant k is
# overwritten with the number SENTINEL + 4k + c, so that make_shader() finds it again in the text and can put the
# constant's meaning there.
SENTINEL = 9000.0

# ---------------------------------------------------------------- geometry
# vertex formats by the game's number: (how to read it, bytes); 57 and 58 are packed, see read_attr()
FMT = {2: ('>2f', 8), 3: ('>3f', 12), 4: ('>4f', 16), 20: ('>4I', 16)}


def unpack_cmp(w):
    """three signed numbers of 11, 11 and 10 bits in one word -> -1 .. 1 (normals)"""
    def s(x, bits):
        x &= (1 << bits) - 1
        return x - (1 << bits) if x >> (bits - 1) else x
    return (s(w, 11) / 1023.0, s(w >> 11, 11) / 1023.0, s(w >> 22, 10) / 511.0)


def read_attr(src, at, count, stride, offset, fmt):
    out = []
    for i in range(count):
        p = at + i * stride + offset
        if fmt in FMT:
            f, n = FMT[fmt]
            out.append(struct.unpack(f, src[p:p + n]))
        elif fmt == 57:
            out.append(unpack_cmp(struct.unpack('>I', src[p:p + 4])[0]))
        elif fmt == 58:
            out.append(tuple(c / 255.0 for c in src[p:p + 4]))
        else:
            raise ValueError('vertex format %d' % fmt)
    return out


def places(src, stem):
    """The stage's own places from mapNN_param_positioning: {'start': [player 1, player 2], 'event': [...],
    'tutorial': [...]}.
    X is mirrored, see mirror(). The viewer uses only start; the others are kept for reference. Each node names its use in "<node>:OpBattlePositioningUsageType" (0, 1, 2); every stage has exactly two start
    places."""
    out = {'start': [], 'event': [], 'tutorial': []}
    pos = os.path.join(src, '..', stem, stem + '_param_m', stem + '_param_positioning.srd')
    if not os.path.isfile(pos):
        return out
    for tag, d, sub in srd.blocks(open(pos, 'rb').read()):
        if tag != '$TRE':
            continue
        use = stage_tree.attributes(sub)
        nodes = stage_tree.tree(d, sub)
        for nd in nodes:
            u = use.get(nd['name'] + ':OpBattlePositioningUsageType')
            if u is None:
                continue
            at, p = list(nd['matrix'][12:15]), nd['parent']
            while p is not None:
                m = nodes[p]['matrix']
                at, p = [sum(at[k] * m[4 * k + j] for k in range(3)) + m[12 + j] for j in range(3)], nodes[p]['parent']
            out[('start', 'event', 'tutorial')[struct.unpack('>I', u[:4])[0]]].append([-at[0], at[1], at[2]])
    return out


def read_vtx(model, d, resources):
    """$VTX data -> (vertex count, {(usage, set): values}, triangles). usage: 1 position, 2 normal, 3 colour,
    4 texture place, 5 tangent, 6 binormal."""
    _, attr_at, _, count, _, _, streams, _, streams_at, _, _ = struct.unpack('>IHHIHBBHHHH', d[:24])
    stream = [struct.unpack('>IB', d[streams_at + 8 * i:streams_at + 8 * i + 5]) for i in range(streams)]
    src, at = model._buffer(*resources[0])
    attrs = {}
    for p in range(attr_at, streams_at - 7, 8):
        _, offset, s, usage, set_, fmt, _ = struct.unpack('>HBBBBBB', d[p:p + 8])
        base, stride = stream[s]
        attrs[(usage, set_)] = read_attr(src, at + base, count, stride, offset, fmt)
    isrc, iat = model._buffer(*resources[1])
    if d[7] == 3:   # numbers of four bytes: a mesh with more than 65535 corners
        n = resources[1][1] // 4
        faces = wide_strips(struct.unpack('>%dI' % n, isrc[iat:iat + 4 * n]))
    else:
        n = resources[1][1] // 2
        faces = srd.strips_to_triangles(struct.unpack('>%dH' % n, isrc[iat:iat + 2 * n]))
    # A few corners of the game's files have no valid place (not a number); the PS3 draws no triangle that has one.
    # Godot would take the box, by which a shape is seen or left out, only from the corners after the last of them.
    places = attrs[(1, 0)]
    lost = {i for i, v in enumerate(places) if not all(map(math.isfinite, v[:3]))}
    if lost and len(lost) < count:
        faces = [f for f in faces if lost.isdisjoint(f)]
        there = next(v for i, v in enumerate(places) if i not in lost)
        attrs[(1, 0)] = [there if i in lost else v for i, v in enumerate(places)]
    return count, attrs, faces


def wide_strips(numbers):
    """srd.strips_to_triangles for numbers of four bytes, where 0xFFFFFFFF starts a new strip"""
    out, first = [], 0
    for i, c in enumerate(numbers):
        if c == 0xFFFFFFFF:
            first = i + 1
        elif i >= first + 2:
            a, b = numbers[i - 2:i] if (i - first) % 2 == 0 else (numbers[i - 1], numbers[i - 2])
            if a != b and b != c and a != c:
                out.append((a, b, c))
    return out


def read_box(d):
    """$VTX data -> the box by which the game chooses a mesh's point lights: middle and half size along the axes, X
    mirrored. The file has a turned box (middle, three directions, half sizes); this is the upright one around it."""
    v = struct.unpack_from('>15f', d, struct.unpack_from('>H', d, 20)[0])
    half = [sum(abs(v[3 + 3 * i + k]) * v[12 + i] for i in range(3)) for k in range(3)]
    return [round(x, 4) for x in (-v[0], v[1], v[2], *half)]


# ---------------------------------------------------------------- shaders
def fp_params(d):
    """$PSD data -> (constants [(semantic, else its name, [ucode offsets])], samplers [(semantic, unit)])."""
    tc, ts = struct.unpack('>HH', d[0xA:0xE])
    consts, samps, names_at = [], [], len(d)
    p = tc
    while tc and p + 12 <= ts:
        name, sem, ptr = struct.unpack('>HHH', d[p:p + 6])
        names_at = min(names_at, name, sem)
        lp, cnt = struct.unpack('>HB', d[ptr:ptr + 3])
        offs = [struct.unpack('>I', d[lp + 4 * i:lp + 4 * i + 4])[0] for i in range(cnt)]
        consts.append((stage_tree.cstr(d, sem) or stage_tree.cstr(d, name), offs))
        p += 12
    p = ts
    while ts and p + 10 <= names_at:
        name, sem = struct.unpack('>HH', d[p:p + 4])
        if name >= len(d) or sem >= len(d):
            break
        names_at = min(names_at, name, sem)
        samps.append((stage_tree.cstr(d, sem), d[p + 4]))
        p += 10
    return consts, samps


def vp_params(d):
    """$VSD data -> constants [(semantic, [registers])]."""
    tc = struct.unpack('>H', d[0xA:0xC])[0]
    out, names_at, p = [], len(d), tc
    while tc and p + 12 <= names_at:
        name, sem, ptr = struct.unpack('>HHH', d[p:p + 6])
        if name >= len(d) or sem >= len(d):
            break
        names_at = min(names_at, name, sem)
        cnt = d[p + 10]
        regs = [struct.unpack('>H', d[ptr + 2 * i:ptr + 2 * i + 2])[0] for i in range(cnt)]
        out.append((stage_tree.cstr(d, sem), regs))
        p += 12
    return out


def programs(shader_srd):
    """name -> (ucode bytes, the block's data for fp_params() or vp_params())"""
    progs, aliases = {}, {}
    for tag, d, sub in srd.blocks(shader_srd):
        if tag not in ('$PSD', '$VSD'):
            continue
        r = stage_tree.rsi_data(sub)
        count, name_at = r[3], struct.unpack('>I', r[12:16])[0]
        names = [s.decode() for s in re.findall(rb'[\x20-\x7e]{4,}', r[name_at:])]
        for i in range(count):
            place, size = struct.unpack('>II', r[16 + 16 * i:24 + 16 * i])
            if place & 0x60000000 or i >= len(names):
                continue
            progs[names[i]] = (r[place:place + size], d)
        if b'SameTable' in r:
            # a list of (name, name of the identical program it uses) pairs
            allnames = [n.decode() for n in re.findall(rb'opbb_shader_\w+\.[pv]cg', r[:r.index(b'SameTable')])]
            aliases.update({allnames[k]: allnames[k + 1] for k in range(0, len(allnames) - 1, 2)})
    # a table can point at a program that is itself only a pointer: a few rounds follow such chains
    for _ in range(8):
        for a, src in aliases.items():
            if a not in progs and src in progs:
                progs[a] = progs[src]
    return progs


def fp_word(f):
    """a number as fragment programs store it: big-endian with the two halves swapped"""
    w = struct.unpack('>I', struct.pack('>f', f))[0]
    return struct.pack('>I', ((w << 16) | (w >> 16)) & 0xFFFFFFFF)


def run(tool, data, tmp):
    """what a decompiler (fpdec.exe, vpdec.exe) prints for one program"""
    with open(tmp, 'wb') as f:
        f.write(data)
    return subprocess.run([tool, tmp], capture_output=True, text=True, check=True).stdout


def mark_cutouts(folder):
    """Write _cutout.txt: the DXT1 textures with 1-bit see-through dots (blocks with colour 0 <= colour 1 that use
    index 3). Godot loads DXT1 without them, so the viewer unpacks these."""
    found = []
    for f in sorted(os.listdir(folder)):
        b = open(os.path.join(folder, f), 'rb').read() if f.endswith('.dds') else b''
        if b[84:88] != b'DXT1':
            continue
        h, w = struct.unpack('<2I', b[12:20])
        end = 128 + ((w + 3) // 4) * ((h + 3) // 4) * 8
        clear = sum(1 for c0, c1, i in struct.iter_unpack('<HHI', b[128:end]) if c0 <= c1 and i & (i >> 1) & 0x55555555)
        if clear * 200 > (end - 128) // 8:   # more than half a percent of the blocks
            found.append(f)
    open(os.path.join(folder, '_cutout.txt'), 'w', newline='').write('\n'.join(found))


# by the game's name for a constant's use. use_lights() puts the stage's ambient and sun colour in, make_shader() lays
# the stage's and the material's own values over the rest.
DEFAULTS = {
    'AMBIENTLIGHTCOLOR': 'vec4(0.45, 0.45, 0.5, 1.0)',
    'DIRECTIONALLIGHTCOLOR': 'vec4(0.9, 0.88, 0.8, 1.0)',
    # the direction the light travels, in view space
    'DIRECTIONALLIGHTDIRECTION': 'vec4(normalize((VIEW_MATRIX * vec4(sun_dir, 0.0)).xyz), 0.0)',
    'UPDIRVIEW': 'vec4(normalize((VIEW_MATRIX * vec4(0.0, 1.0, 0.0, 0.0)).xyz), 0.0)',
    'BACKDIFFUSECORRECTION': 'vec4(0.0)',
    'SPECULARINTENSITY': 'vec4(0.2)',
    'SPECULARPOWER': 'vec4(16.0)',
    'BINARYTHRESHOLD': 'vec4(0.5)',
    'ADJUSTMENT_COLOR': 'vec4(1.0)',   # multiplies a fighter's colour (0 made them black)
    'BINARYFADETHRESHOLD': 'vec4(0.0)',   # captured from the game: 0 = the part is not fading
    # a few see-through parts do the brightness step themselves: the same as tone() and 1 / gamma after it;
    # the minus of the exponent is in the value, the programs have none
    '_SP_SYSTEM_HDR_PARAM': 'vec4(exposure)', '_sp_exposure': 'vec4(-4.0)', '_sp_gamma': 'vec4(1.0 / gamma)',
    '_SP_SYSTEM_SCREEN_PARAM': 'vec4(1280.0, 720.0, 0.00078, 0.00139)',
    # point lights off: colour 0, but range and falloff must not be 0 (the programs divide by them)
    'POINTLIGHT0COLOR': 'vec4(0.0)', 'POINTLIGHT0POSITION': 'vec4(0.0, 0.0, 0.0, 1.0)',
    'POINTLIGHT0RANGE': 'vec4(1.0)', 'POINTLIGHT0ATTENUATION': 'vec4(1.0, 0.0, 0.001, 0.1)',
    'POINTLIGHT1COLOR': 'vec4(0.0)', 'POINTLIGHT1POSITION': 'vec4(0.0, 0.0, 0.0, 1.0)',
    'POINTLIGHT1RANGE': 'vec4(1.0)', 'POINTLIGHT1ATTENUATION': 'vec4(1.0, 0.0, 0.001, 0.1)',
}


# make_shader(relight=True): light 1 from everywhere and nothing else, which leaves the bare surface colour. For
# fighters the stage's lamps, the sky and ground colours and the rim light stay in.
RELIT = {'AMBIENTLIGHTCOLOR': 'vec4(1.0)', 'DIRECTIONALLIGHT1COLOR': 'vec4(0.0)',
        'DIRECTIONALLIGHTCOLOR': 'vec4(0.0)', 'SPECULARINTENSITY': 'vec4(0.0)'}


def read_lights(b):
    """mapNN_param_light.ld: 16 bytes, then 144 bytes per light (0 ambient, 1 sun, then point lights). 'raw' = the
    first 35 of its 36 numbers, kept in scene.json for reference."""
    out = []
    for at in range(16, len(b) - 143, 144):
        v = struct.unpack('>36f', b[at:at + 144])
        out.append({'color': v[0:3], 'rotation': v[4:7], 'position': v[8:11], 'intensity': v[25], 'raw': v[:35]})
    return out


def mirror(q):
    """The game's X axis points the other way than Godot's (a real screenshot is the mirror image of an unchanged
    export), so everything is written with X negated. A 4x4 matrix is mirrored on both sides."""
    return [-v if (i % 4 == 0) != (i < 4) else v for i, v in enumerate(q)]


def use_lights(lights):
    """Put a stage's ambient and sun colour into DEFAULTS; returns the direction the sun light travels."""
    if len(lights) < 2:
        return (0.3, -0.8, 0.5)
    amb, d = lights[0], lights[1]
    DEFAULTS['AMBIENTLIGHTCOLOR'] = 'vec4(%.4f, %.4f, %.4f, 1.0)' % tuple(c * amb['intensity'] for c in amb['color'])
    DEFAULTS['DIRECTIONALLIGHTCOLOR'] = 'vec4(%.4f, %.4f, %.4f, 1.0)' % tuple(c * d['intensity'] for c in d['color'])
    x, y, z = travel_direction(d['rotation'][0], d['rotation'][1])
    return (-x, y, z)   # X mirrored, see mirror()


def travel_direction(rx, ry):
    """Direction of a light that looks along -Z, turned by rx about X, then ry about Y."""
    x, y, z = 0.0, math.sin(rx), -math.cos(rx)
    return (x * math.cos(ry) + z * math.sin(ry), y, -x * math.sin(ry) + z * math.cos(ry))


def replace_shadow_reads(text):
    """The "us" programs read the sun's two shadow maps (units 7 and 8; 1 = lit). Those reads become shadow_in."""
    out, at = [], 0
    for m in re.finditer(r'texture\(tex[78], ', text):
        if m.start() < at:
            continue
        i, depth = m.end(), 1
        while depth:
            depth += {'(': 1, ')': -1}.get(text[i], 0)
            i += 1
        out += [text[at:m.start()], 'vec4(shadow_in)']
        at = i
    return ''.join(out) + text[at:]


def object_boxes(recs):
    """The game chooses the point lights once for a whole object (all meshes of one node): each mesh gets the box
    around the boxes of all of them."""
    objects = {}
    for r in recs:
        if 'light_box' in r:
            objects.setdefault(r['name'].rsplit(':', 1)[0], []).append(r)
    for group in objects.values():
        boxes = [r['light_box'] for r in group]
        low = [min(b[k] - b[k + 3] for b in boxes) for k in range(3)]
        high = [max(b[k] + b[k + 3] for b in boxes) for k in range(3)]
        for r in group:
            r['light_box'] = [round((a + b) / 2, 4) for a, b in zip(low, high)] + [
                    round((b - a) / 2, 4) for a, b in zip(low, high)]


def attack_light_slots(values):
    """The point lights of a stage's programs, open for the lights of attacks, see ATTACK_LIGHT."""
    for i in '01':
        for use in ('COLOR', 'RANGE', 'ATTENUATION', 'POSITION'):
            values['POINTLIGHT%s%s' % (i, use)] = 'point%s_%s' % (i, use.lower())


# %(n)s = the place's number. attack_lights is a table filled by stage_lamps.gd, one column per light: colour with the
# reach in w, fall-off, place in the world. light_pick says per piece which column goes where; 0 = the stage's own lamp.
ATTACK_LIGHT = '''	vec4 point%(n)s_color = %(COLOR)s; vec4 point%(n)s_range = %(RANGE)s;
	vec4 point%(n)s_attenuation = %(ATTENUATION)s; vec4 point%(n)s_position = %(POSITION)s;
	if (light_pick.%(xy)s > 0) {
		vec4 a = texelFetch(attack_lights, ivec2(light_pick.%(xy)s, 0), 0);
		point%(n)s_color = vec4(a.rgb, 1.0); point%(n)s_range = vec4(a.a);
		point%(n)s_attenuation = texelFetch(attack_lights, ivec2(light_pick.%(xy)s, 1), 0);
		point%(n)s_position = vec4((VIEW_MATRIX * vec4(texelFetch(attack_lights, ivec2(light_pick.%(xy)s, 2), 0).xyz, 1.0)).xyz, 1.0);
	}'''


def picture_moves(blob):
    """pictures that wander over their surface (clouds, streams, the light running along the edge of a stage), from the
    block $ANM of a model: {picture: [track for u, track for v]}, a track = (value at the start, at the end, steps
    for one round). The records are those of visibility.py with kind 3 (u) and 4 (v), 60 steps a second."""
    moves = {}
    for tag, d, _ in srd.blocks(blob):
        if tag != '$ANM' or len(d) < 0x26:
            continue
        at, count = struct.unpack('>I', d[0x18:0x1C])[0], struct.unpack('>H', d[0x24:0x26])[0]
        for i in range(count):
            name, kind, keys, times, values, fixed = struct.unpack('>I4If', d[at + 24 * i:at + 24 * i + 24])
            if kind >> 24 not in (3, 4):
                continue
            t = struct.unpack('>%df' % keys, d[times:times + 4 * keys])
            v = struct.unpack('>%df' % keys, d[values:values + 4 * keys]) or (fixed,)
            assert keys < 3, 'a picture with more than two keys'   # none in the game
            moves.setdefault(stage_tree.cstr(d, name), [(0.0, 0.0, 60.0)] * 2)[(kind >> 24) - 3] = (v[0], v[-1],
                    t[-1] if keys == 2 and t[-1] > 0.0 else 60.0)
    return moves


FIGHT_PICTURES = ('render.dds', 'uv_monitor_2p_template.dds')   # stage_view.gd has the same names


def fight_picture(text, unit):
    """Stage 09's big screen shows the running fight: the game puts a copy of the finished picture in the place of this
    texture, after the tone map, and draws the screen on top. The viewer gives light values / 4 instead (stage_view.gd
    FIGHT_PICTURES) and says so with fight_on. fight_box = the part of the game's window that picture has: the screen of
    the smaller stage cuts the left half out of the whole."""
    text = text.replace('texture(%s, ' % unit, 'fight(%s, ' % unit)
    code = ('uniform bool fight_on = false;\nuniform vec4 fight_box = vec4(0.0, 0.0, 1.0, 1.0);\n'
            'vec4 fight(sampler2D t, vec2 uv) { vec4 c = texture(t, fight_on ? (uv - fight_box.xy) / fight_box.zw : uv); '
            'return fight_on ? vec4(pow(tone(4.0 * c.rgb), vec3(1.0 / gamma)), 1.0) : c; }\n')
    text = re.sub(r'\tALBEDO = finish\(max\(c\.rgb .*?, vec3\(0\.0\)\), (.*)\);\n',
            r'\tvec4 how = \1;\n\tALBEDO = how.a < 0.0 '
            r'? c.rgb * 0.25 : to_linear(clamp(c.rgb * how.a + how.rgb, vec3(0.0), vec3(1.0)));\n', text)
    return text.replace('void vertex() {', code + 'void vertex() {', 1)


def moving_values(slots, moves):
    """the shader values UVOFFSET, UVOFFSET1 ... of a material: one for each of its pictures that wander, in the order
    of its slots. step_N: how far the game is in a round of N steps (stage_motion.gd), below 0 = not told"""
    found = [moves[picture] for _, picture in slots if picture in moves]
    return {'UVOFFSET%s' % (k or ''): 'vec4(%s, 0.0, 1.0)'
            % ', '.join('%.5f' % a if a == b
            else '%.5f + %.5f * fract((step_%d < 0.0 ? TIME * 60.0 : step_%d) / %.1f)' % (a, b - a, s, s, s)
            for a, b, s in one) for k, one in enumerate(found)}


def make_shader(mat, progs, variant, tmp, report, blend=False, sun=(0.3, -0.8, 0.5), relight=False, params=None,
        look=None, draw='mix'):
    """relight: the same program with light 1 everywhere, so only its surface colour is left, and that colour, the
    program's own per-pixel normal and the light map (as occlusion) go to Godot's lights and shadows.
    params: this material's own shader values, look: the stage's values (look_params.py).
    blend, draw: a see-through part and its way ('mix', 'add', 'mix_screen', 'add_screen', see drawing_groups()).
    Returns (shader text, texture units it reads, {unit: the game's name for its use}), or None without a program."""
    look = look or {}
    defaults = dict(DEFAULTS, **look_params.stage_params(look))
    defaults.update({k: look_params.OWN.get(k, v) for k, v in (params or {}).items()})
    if relight:
        defaults.update(RELIT)
    points = None
    if not relight and not defaults['POINTLIGHT0COLOR'].startswith('st_'):   # st_: a fighter, whose lights are uniforms
        points = dict(defaults)
        attack_light_slots(defaults)
    pmat = mat.replace(':', '')   # the program names drop the ':' of a material's name space
    pn, vn = 'opbb_shader_%s_%s.pcg' % (pmat, variant), 'opbb_shader_%s_%s.vcg' % (pmat, variant)
    if pn not in progs or vn not in progs:
        report.append('%s: no %s programs' % (mat, variant))
        return None
    fucode, fdata = progs[pn]
    vucode, vdata = progs[vn]
    consts, samps = fp_params(fdata)
    uc = bytearray(fucode)
    patched = {}
    for k, (sem, offs) in enumerate(consts):
        for o in offs:
            for c in range(4):
                uc[o + 4 * c:o + 4 * c + 4] = fp_word(SENTINEL + 4 * k + c)
        patched[k] = sem
    fh = run(FPDEC, bytes(uc), tmp)
    vh = run(VPDEC, vucode, tmp)
    flines, fctx = sc.fp_body(fh)
    vlines, vctx = sc.vp_body(vh)
    ftext = '\n'.join('\t' + l for l in flines)
    # the marked constants back to what they mean (see SENTINEL)
    for k, sem in patched.items():
        vals = ', '.join('%.1f' % (SENTINEL + 4 * k + c) for c in range(4))
        expr = defaults.get(sem, 'vec4(0.0)')
        if sem not in defaults:
            report.append('%s: constant %s set to 0' % (mat, sem))
        ftext = ftext.replace('vec4(%s)' % vals, '(%s)' % expr)
        if '%.1f' % (SENTINEL + 4 * k) in ftext:
            report.append('%s: constant %s used in a form not replaced' % (mat, sem))
    vconst = {}
    for sem, regs in vp_params(vdata):
        for i, r in enumerate(regs):
            vconst[r] = (sem, i)
    vdecl = []
    for r in sorted(vctx.get('consts', ())):
        sem, i = vconst.get(r, ('', 0))
        if sem == 'WORLDVIEWPROJECTION':
            vdecl.append('vec4 vp_c%d = (PROJECTION_MATRIX * MODELVIEW_MATRIX)[%d];' % (r, i))
        elif sem == 'WORLDVIEW':
            vdecl.append('vec4 vp_c%d = MODELVIEW_MATRIX[%d];' % (r, i))
        else:
            vdecl.append('vec4 vp_c%d = vec4(0.0);' % r)
            report.append('%s: vertex constant %d (%s) set to 0' % (mat, r, sem or '?'))
    shadowed = not relight and re.search(r'texture\(tex[78], ', ftext) is not None
    if shadowed:
        ftext = replace_shadow_reads(ftext)
    pull = any(sem == 'SHADOWBRIGHTNESSPULLUPRATE' for sem in patched.values())
    units = sorted(u for u in fctx.get('units', ()) if not (shadowed and u in (7, 8)))
    unit_sem = {u: sem for sem, u in samps}
    # A stage program makes the third direction of a relief picture itself, as cross(T, N). A cross product changes its
    # sign in a mirrored world (see mirror(); the game's camera matrix is a plain turn, so nothing takes that back):
    # the picture's up and down are swapped instead. Programs that also read the tangent's w (fighters) are put right
    # there, see fighter_to_godot.py.
    # A relief picture is known by how it is read, only y and w: the NORMALMAP samplers also hold masks and colours.
    vtext = '\n'.join(vlines)
    if '(v[14])' in vtext and not re.search(r'\(v\[14\]\)\.\w*w', vtext):
        ftext = re.sub(r'^(\s*_v = \(texture\(tex\d+, .*\);)(\n\s*[rh]\[\d+\]\.yw = _v\.yw;)$',
                r'\1 _v.y = 1.0 - _v.y;\2', ftext, flags=re.M)
    out_reg = fctx['outputs'].get(0, 'r[0]')
    lit = False
    if relight:
        m = re.search(r'_v = vec4\(\(dot\((.*?)\.xyz, \(\(-\(+vec4\(normalize\(\(VIEW_MATRIX \* vec4\(sun_dir.*\n',
                ftext)
        if m:
            lit = True
            ftext = ftext[:m.start()] + 'surface_normal = %s.xyz; ' % m.group(1) + ftext[m.start():]
            lm = [u for u in units if unit_sem.get(u) == 'TEXUNIT6']
            for u in lm:
                ftext = re.sub(r'texture\(tex%d, (.*?\.xy)\)' % u, r'lightmap(texture(tex%d, \1), baked)' % u, ftext)
    varyings = ['tc%d' % i for i in range(10)] + ['col0', 'col1']
    vout = vctx['outputs']
    lines = ['shader_type spatial;', 'render_mode %scull_disabled%s;'
            % ('' if lit else 'ambient_light_disabled, specular_disabled, fog_disabled, ' if shadowed
            else 'unshaded, ', (', depth_draw_never' + (', blend_add' if 'add' in draw else '')) if blend else ''),
            '// J-Stars material %s, from the game programs %s and %s' % (mat, pn, vn),
            'uniform vec3 sun_dir = vec3(%.4f, %.4f, %.4f);' % tuple(sun),
            'uniform float unlit_gain = 1.0; // new lighting: brightness of skies and lamps',
            'uniform float roughness = 0.85;'] + ['uniform float %s = -1.0;' % n
            for n in sorted(set(re.findall(r'\bstep_\d+\b', vtext + ftext)))] + [
            'vec4 lightmap(vec4 t, inout float baked) { float l = dot(t.rgb, vec3(0.2125, 0.7154, 0.0721)); baked = clamp(l * 2.0, 0.0, 1.0); return vec4(0.5 * mix(vec3(1.0), min(t.rgb / max(l, 0.02), vec3(2.0)), 0.7), 0.5); }', \
            ] + look_params.screen_code(look) + ['uniform vec4 %s;' % u for u in look_params.OWN.values()
            if re.search(r'\b%s\b' % u, ftext)]
    if shadowed:
        lines += ['varying vec3 in_shade; varying vec3 in_sun; varying vec4 fog_left;']
    if blend and draw == 'add' and not relight:
        lines += look_params.LIGHT_OF
    for u in units:
        # look_params.set_colour_space() adds source_color where the texture is stored in screen colours
        lines.append('uniform sampler2D tex%d : filter_linear_mipmap_anisotropic, repeat_enable; // %s'
                % (u, unit_sem.get(u, '?')))
    lines += ['varying vec4 %s;' % v for v in varyings]
    lines += ['float vp_mul1(float a, float b) { return (a == 0.0 || b == 0.0) ? 0.0 : a * b; }',
            'vec4 vp_mul(vec4 a, vec4 b) { return vec4(vp_mul1(a.x, b.x), vp_mul1(a.y, b.y), vp_mul1(a.z, b.z), vp_mul1(a.w, b.w)); }',
            'float vp_dot3(vec4 a, vec4 b) { vec4 m = vp_mul(a, b); return m.x + m.y + m.z; }',
            'float vp_dot4(vec4 a, vec4 b) { vec4 m = vp_mul(a, b); return m.x + m.y + m.z + m.w; }',
            'void vertex() {', '\tvec4 v[16];', '\tfor (int i = 0; i < 16; i++) { v[i] = vec4(0.0); }',
            '\tv[0] = vec4(VERTEX, 1.0); v[2] = vec4(NORMAL, 0.0); v[3] = COLOR; v[4] = CUSTOM2;',
            '\tv[8] = vec4(UV, 0.0, 1.0); v[9] = vec4(UV2, 0.0, 1.0);',
            '\tv[10] = vec4(CUSTOM0.xy, 0.0, 1.0); v[11] = vec4(CUSTOM0.zw, 0.0, 1.0);',
            '\tv[14] = vec4(TANGENT, dot(cross(NORMAL, TANGENT), BINORMAL) < 0.0 ? -1.0 : 1.0); v[15] = vec4(CUSTOM1.xyz, 0.0);',
            '\tvec4 r[32]; vec4 o[16];', '\tfor (int i = 0; i < 32; i++) { r[i] = vec4(0.0); }',
            '\tfor (int i = 0; i < 16; i++) { o[i] = vec4(0.0, 0.0, 0.0, 1.0); }',
            '\tvec4 cc[2]; cc[0] = vec4(0.0); cc[1] = vec4(0.0);', '\tvec4 _v; vec4 _p;']
    lines += ['\t' + l for l in vdecl]
    lines += ['\t' + l for l in vlines]
    for k, reg in vout.items():
        lines.append('\t%s = %s;' % (k.replace('t', 'tc'), reg))
    lines += ['}', 'void fragment() {']
    places = [i for i in '01' if points and re.search(r'\bpoint%s_' % i, ftext)]
    if places:
        at = next(i for i, l in enumerate(lines) if l.startswith('uniform '))
        lines[at:at] = ['instance uniform ivec2 light_pick = ivec2(0);',
                'uniform sampler2D attack_lights : filter_nearest, repeat_disable;']
        lines += [ATTACK_LIGHT % dict({k[11:]: v for k, v in points.items() if k.startswith('POINTLIGHT' + i)}, n=i,
                xy='xy'[int(i)]) for i in places]
    if shadowed:   # the program runs twice, fully in shadow and fully lit; light() mixes the two by Godot's shadow
        lines += ['\tvec4 both[2];', '\tfor (int side = 0; side < 2; side++) {', '\tfloat shadow_in = float(side);']
    lines += ['\tvec4 r[48]; vec4 h[48];',
              '\tfor (int i = 0; i < 48; i++) { r[i] = vec4(0.0); h[i] = vec4(0.0); }',
              '\tfloat baked = 1.0; vec3 surface_normal = NORMAL;',
              '\tvec4 cc0 = vec4(0.0); vec4 cc1 = vec4(0.0); vec4 _v; vec4 _p;',
              ftext,
              '\tvec4 c = %s;' % out_reg]
    # depth is written from r1.z, last of all a plain copy; see-through dots and dots of a fading part get depth 10
    tail = ftext[:ftext.rfind('\tr[1].z = _v.z;')].rstrip().rsplit('\n', 1)[-1]
    if 'FRAGCOORD).zzzz' in ftext or (re.search(r'vec4\([^()]*\b10\.0\b', ftext)
            and re.fullmatch(r'\s*_v = \(\(r\[\d+\]\)\.(xxxx|yyyy|zzzz|wwww)\);', tail)):
        lines.append('\tif (r[1].z > 1.5) { discard; } // the program pushes see-through dots out of the depth range')
    if relight:
        lines += ['\tvec3 colour = max(c.rgb * %s, vec3(0.0));' % ('0.25' if blend else '(0.25 / max(c.a, 0.0001))')]
        if blend:
            lines.append('\tALPHA = clamp(c.a, 0.0, 1.0);')
        if lit:
            lines += [
                    '\tALBEDO = min(colour, vec3(1.0)); NORMAL = normalize(surface_normal); ROUGHNESS = roughness; SPECULAR = 0.3;',
                    '\tAO = baked; AO_LIGHT_AFFECT = 0.35;']
        else:
            lines.append('\tALBEDO = colour * unlit_gain;')
    else:
        # opaque: the colour target holds colour / m with alpha 0.25 / m (m = brightest channel, at least 0.25).
        # The see-through parts of the group alphaHdr hold half their light; the game draws them into a picture of
        # their own and adds that twice to the scene
        decode = 'max(c.rgb * %s, vec3(0.0))' % (
                '(0.25 / max(c.a, 0.0001))' if not blend else '2.0' if draw in ('mix', 'add') else '0.25')
        fog = look_params.fog_expression(look)
        # Parts drawn after the tone map and the fogs: the program's colour is the screen colour, and some programs lay
        # the stage's height fog over it themselves, as their last step and by the same formula as fog_step().
        if blend and 'screen' in draw and 'FOG_COLOR' not in patched.values():
            fog = fog.split(' : ')[0] + ' : vec4(0.0, 0.0, 0.0, 1.0)'
        at = lines.index('void fragment() {') + 1
        lines[at:at] = look_params.water_clip(look)
        if shadowed:
            after = blend and 'screen' in draw
            lines += ['\tboth[side] = vec4(%s, clamp(c.a, 0.0, 1.0));' % decode, '\t}',
                      '\tin_shade = both[0].rgb; in_sun = both[1].rgb; fog_left = %s;' % fog, '\tALBEDO = vec3(1.0);']
            if blend:
                lines.append('\tALPHA = both[1].a;')
            lines += ['}', 'void light() {', '\tif (LIGHT_IS_DIRECTIONAL) {',
                    '\t\tfloat lit_share = %s;' % ('min(ATTENUATION / 0.6, 1.0)' if pull else 'ATTENUATION'),
                    '\t\tvec3 seen = mix(in_shade, in_sun, lit_share); DIFFUSE_LIGHT = fog_left.a < 0.0 ? seen : to_linear(clamp(seen * 4.0 * fog_left.a + fog_left.rgb, vec3(0.0), vec3(1.0)));'
                    if after else '\t\tDIFFUSE_LIGHT = finish(mix(in_shade, in_sun, lit_share), fog_left);', '\t}']
        else:
            if blend and 'screen' in draw:
                lines.append('\tvec4 how = %s;' % fog)
                lines.append(
                        '\tALBEDO = how.a < 0.0 ? max(c.rgb * 0.25, vec3(0.0)) : to_linear(clamp(c.rgb * how.a + how.rgb, vec3(0.0), vec3(1.0)));')
            elif blend and draw == 'add':
                # added to the light before the tone map (the moon's halo on 06): what the screen gets is the
                # brightness curve of both together, less that of the light behind
                lines += ['\tvec4 how = %s;' % fog,
                        '\tvec3 back = light_of(textureLod(screen, SCREEN_UV, 0.0).rgb, how);',
                        '\tALBEDO = max(finish(back + %s * clamp(c.a, 0.0, 1.0), how) - finish(back, how), vec3(0.0));'
                        % decode]
            else:
                lines.append('\tALBEDO = finish(%s, %s);' % (decode, fog))
            if blend:
                lines.append('\tALPHA = %s;' % ('1.0' if draw == 'add' else 'clamp(c.a, 0.0, 1.0)'))
    lines.append('}')
    return '\n'.join(lines) + '\n', units, unit_sem


def plain_shader(mat, look, new):
    """For a material without a usable program (the corn of stage 03, simpler far models of stage 04, or one whose
    program could not be converted): its colour picture alone, as light with alpha 1. new: the text for LOOK=new,
    without the game's tone map and fog. Checked on a real picture (the corn): picture 229 236 161 gives 176 180 131, on
    the screen 175 179 131."""
    lines = ['shader_type spatial;', 'render_mode unshaded, cull_disabled;',
            '// J-Stars material %s: no program in the stage file, colour picture only' % mat, \
            ] + look_params.screen_code(look) + [
            'uniform sampler2D tex0 : filter_linear_mipmap_anisotropic, repeat_enable, source_color;',
            'void fragment() {']
    lines += ['\tALBEDO = texture(tex0, UV).rgb;'] if new else look_params.water_clip(look) + [
            '\tALBEDO = finish(texture(tex0, UV).rgb * 0.25, %s);' % look_params.fog_expression(look)]
    return '\n'.join(lines + ['}']) + '\n'


def drawing_groups(blob):
    """Mesh name -> its drawing group ($MSH, text at the offset in +8): '' opaque, 'alphaHdr' see-through on the light
    values before the tone map, 'alpha', 'alpha0' .. 'alpha15' see-through on the finished screen colours, in that
    order."""
    out = {}
    for tag, d, sub in srd.blocks(blob):
        if tag == '$MSH':
            out[srd.resource_info(sub)[1]] = d[struct.unpack('>H', d[8:10])[0]:].split(b'\0', 1)[0].decode('latin1')
    return out


def coordinate_sets(blob):
    """Mesh name -> {picture's use such as COLORMAP0: number of the coordinate set it takes} ($MSH: number of sets in
    byte 0x11, of links in 0x12, the sets' names at the offset in 0x0C, the links (use, set) at the one in 0x0E)"""
    out = {}
    for tag, d, sub in srd.blocks(blob):
        if tag == '$MSH':
            sets_at, links_at = struct.unpack('>2H', d[12:16])
            sets = struct.unpack_from('>%dH' % d[17], d, sets_at)
            links = [struct.unpack_from('>2H', d, links_at + 4 * i) for i in range(d[18])]
            out[srd.resource_info(sub)[1]] = {stage_tree.cstr(d, use): sets.index(s) for use, s in links if s in sets}
    return out


def bound_sets(attrs, uses, links):
    """the coordinate sets of a mesh as the game hands them to the program: input n gets the set that the mesh names
    for the first of the program's pictures that reads input n, else set n. uses: [(picture's use, n)]"""
    given = {}
    for use, n in uses:
        if use in links and (4, links[use]) in attrs:
            given.setdefault(n, attrs[(4, links[use])])
    return {**{s: v for (u, s), v in attrs.items() if u == 4}, **given}


def see_through(blob):
    """Mesh name -> (way, order, casts a shadow, receives one) of a model's see-through parts: the drawing group says
    that and when, the node's OpbbBlendMode 1 = added to the picture. Ways as for make_shader()."""
    out, groups = {}, drawing_groups(blob)
    for tag, d, sub in srd.blocks(blob):
        for nd in stage_tree.tree(d, sub) if tag == '$TRE' else ():
            at = lambda k: (nd['attr'].get(k) or (0,))[0]
            for name in nd['meshes']:
                group = groups.get(name, '')
                if group.startswith('alpha'):
                    num = re.search(r'(\d+)$', group)
                    out[name] = (('add' if at('OpbbBlendMode') == 1 else 'mix') + ('' if 'Hdr' in group else '_screen'),
                            (0 if 'Hdr' in group else 100) + (int(num.group(1)) + 1 if num else 0),
                            at('OpbbShadowCaster'), at('OpbbShadowReceiver'))
    return out


def two_sided(blob):
    """Names of the meshes the game draws from both sides ($MSH byte 19 = 1); all others show their front only.
    Checked in saved frames of 04, 08 and 11: 91 of 91 marked meshes without culling, 934 of 935 others with it."""
    return {srd.resource_info(sub)[1] for tag, d, sub in srd.blocks(blob) if tag == '$MSH' and d[19] == 1}


def door_screens(blob):
    """Stage 11: a picture screen stands behind each of 24 doors and shows once its door is broken. From the file of
    places: [(node, number of the door)]; the number is the one its breakable piece has (stage_tree.Pieces)."""
    out = []
    for tag, d, sub in srd.blocks(blob):
        if tag == '$TRE':
            at, r = stage_tree.attributes(sub), stage_tree.rsi_data(sub)
            for nd in stage_tree.tree(d, sub):
                door = at.get(nd['name'] + ':OpMapGimmickFusumaBreakLink')
                if door:
                    name = stage_tree.cstr(r, struct.unpack('>I', door[:4])[0])
                    out.append((nd, stage_tree.name_hash(name)))
    return out


def main():
    src, out = sys.argv[1], sys.argv[2]
    variant = sys.argv[sys.argv.index('--variant') + 1] if '--variant' in sys.argv else 'fu'
    os.makedirs(os.path.join(out, 'textures'), exist_ok=True)
    os.makedirs(os.path.join(out, 'shaders'), exist_ok=True)
    # scene.json gets its name last: a stage without it is not converted (or was stopped half way)
    scene = os.path.join(out, 'scene.json')
    if os.path.exists(scene):
        os.replace(scene, scene + '.part')
    stem = next(n for n in sorted(os.listdir(src)) if re.fullmatch(r'map\d\d(_2p)?\.srd', n))[:-4]
    smaller = stem.endswith('_2p')   # the smaller stage of 2 Players
    rd = lambda n: open(os.path.join(src, n), 'rb').read() if os.path.isfile(os.path.join(src, n)) else b''
    model = srd.Model(rd(stem + '.srd'), b'', rd(stem + '.srdv'))
    tex = srd.Model(rd(stem + '_texture.srd'), b'', rd(stem + '_texture.srdv'))
    progs = programs(rd(stem + '_shader.srd'))
    report = []
    screen_colours = look_params.screen_colours(srd, tex.srd)
    srgb = set()   # the same as names of written files, without ending
    tmp = os.path.join(out, '_prog.bin')

    # lights of the stage
    param = os.path.join(src, '..', stem, stem + '_param_m', stem + '_param')
    lights = read_lights(open(param + '_light.ld', 'rb').read()) if os.path.isfile(param + '_light.ld') else []
    sun = use_lights(lights)
    look = look_params.stage_look(stem[:5])
    if smaller:   # with two pictures on the screen the game leaves the haze out
        look['two_views'] = True
        for v in look.get('screen', {}).values():
            v['height_fog']['on'] = 0
    fx_count = stage_effects.run(int(stem[3:5]), out, '2p' if smaller else '')   # fire, smoke, lights
    fx = json.load(open(os.path.join(out, 'effects', 'effects.json'))) if fx_count else {'places': []}
    if fx_count and look:
        look['fx_lights'] = look_params.effect_lights(fx)

    # the stage tree: place, light map and flags of every mesh
    IDENT = [1.0 if i % 5 == 0 else 0.0 for i in range(16)]
    place = {}
    mul = lambda a, b: [sum(a[4 * i + k] * b[4 * k + j] for k in range(4)) for i in range(4) for j in range(4)]

    pieces = stage_tree.Pieces()   # what can break, in the whole stage
    pieces.add(srd.blocks(model.srd))

    motion = stage_motion.Moves()   # what moves by itself

    def walk(blob, more=b''):
        moving = stage_motion.tracks(blob, more)
        for tag, d, sub in srd.blocks(blob):
            if tag != '$TRE':
                continue
            nodes = stage_tree.tree(d, sub, pieces)
            for nd in nodes:
                m, p = list(nd['matrix']), nd['parent']
                nd['world'] = m if p is None else mul(m, nodes[p]['world'])
                nd['steps'] = [(m, moving.get(nd['name']))] + (nodes[p]['steps'] if p is not None else [])
            yield nodes

    # placed objects (buildings, breakable ground, ...): mapNN_locator_obj holds the models (number after "id" in the
    # name), nodes of the stage and of param_locator say which models stand where (up to 3: near, middle, far)
    obj_name = stem + '_locator_obj'
    objf = lambda d, e: open(os.path.join(src, '..', stem, stem + d, obj_name + e), 'rb').read()
    objects = None
    spots, distances = {}, []
    try:
        objects = srd.Model(objf('_m', '.srd'), b'', objf('_v', '.srdv'))
        pieces.add(srd.blocks(objects.srd))
        blobs = [model.srd]
        if os.path.isfile(param + '_locator.srd'):
            blobs.append(open(param + '_locator.srd', 'rb').read())
        want_file = stage_tree.name_hash(obj_name)
        there = {nodes[0].get('object_index'): nodes for nodes in walk(objects.srd)}
        absent = 0
        for blob in blobs:
            for nodes in walk(blob):
                for nd in nodes:
                    files, idx = nd['attr'].get('OpLocatorFileNameHash'), nd['attr'].get('OpLocatorModelIndex')
                    if files and idx and files[0] == want_file:
                        # Three models: near, middle, far (func_003629E4). One that is named (not 0) but not in the
                        # file: the game leaves the whole object out. No middle or far one: the next nearer one stays
                        # (func_003956F8).
                        if any(k and k not in there for k in idx[:3]) or idx[0] not in there:
                            absent += 1
                            continue
                        three = [idx[0], idx[1] or idx[0], 0]
                        three[2] = idx[2] or three[1]
                        # how far each is used, from the camera to the object's own origin (func_003959C8): near,
                        # middle, 1 = gone beyond, that distance
                        info = next((v for a, v in nd['attr'].items() if 'LODModelInfo' in a and len(v) >= 4), None)
                        info = [struct.unpack('>f', struct.pack('>I', v))[0]
                                for v in (info[0], info[1], info[3])] + [info[2]] if info else [30.0, 60.0, 100.0, 0]
                        masks = {}
                        for level, k in enumerate(three):
                            masks[k] = masks.get(k, 0) | 1 << level
                        number = -1
                        if len(masks) > 1 or info[3]:
                            number = len(distances)
                            distances.append({'at': [-nd['world'][12]] + list(nd['world'][13:15]), 'near': info[0],
                                    'middle': info[1], 'gone': info[2] if info[3] else 0.0})
                        for k, mask in masks.items():
                            spots.setdefault(k, []).append((nd['world'], nd['lightmap'], [number, mask], nd['steps']))
        if absent:
            report.append('%d placed objects left out: a model they name is not in the file' % absent)
    except OSError:
        report.append('no placed-object file')

    parts = [('', model)]
    if objects:
        parts.append(('obj/', objects))
    # the scales of stage 10 (map10_gimmick_balance1 / 2: hanging bells, cages); the other stages have empty files of
    # that name. Their nodes hold the place in the world, textures and programs are the stage's own.
    for n in (1, 2):
        try:
            g = lambda d, e: open(os.path.join(src, '..', stem, stem + d, '%s_gimmick_balance%d%s' % (stem, n, e)),
                    'rb').read()
            if len(g('_m', '.srd')):
                parts.append(('bal%d/' % n, srd.Model(g('_m', '.srd'), b'', g('_v', '.srdv'))))
        except OSError:
            pass
    screens = []
    try:
        g = lambda d, n: open(os.path.join(src, '..', stem, stem + d, stem + n), 'rb').read()
        screens = door_screens(g('_m', '_gimmick_fusuma_positioning'))
        parts.append(('screen/', srd.Model(g('_m', '_em_f00.srd'), b'', g('_v', '_em_f00.srdv'))))
    except OSError:
        pass
    for prefix, part in parts:
        if prefix not in ('', 'obj/'):   # those are in already
            pieces.add(srd.blocks(part.srd))

    for prefix, part in parts:
        file = obj_name if prefix == 'obj/' else '%s_gimmick_balance%s_loop_anim' % (stem, prefix[3]) \
                if prefix.startswith('bal') else ''
        own = stage_motion.beside(os.path.join(src, '..', stem, stem + '_m', file)) if file else b''
        for nodes in walk(part.srd, own):
            inst = None
            if prefix == 'obj/':
                inst = spots.get(nodes[0].get('object_index'))
                if not inst:
                    continue
            if prefix == 'screen/':   # the file of places has no groups that are moved: a node's matrix is its place
                inst = [(nd['matrix'], nd['lightmap'], [-1, 7], [(nd['matrix'], None)]) for nd, _ in screens]
            for nd in nodes:
                for mesh_name in nd['meshes']:
                    at = lambda k: (nd['attr'].get(k) or (0,))[0]
                    # a placed object's light map is stored at the place, so two places of one model can be shaded
                    # differently
                    place[prefix + mesh_name] = {'matrix': nd['world'],
                            'instances': [mul(nd['world'], w) for w, _, _, _ in inst] if inst else None,
                            'levels': [l for _, _, l, _ in inst] if inst else None,
                            'chains': [motion.chain(nd['steps'] + s)
                                    for s in ([one[3] for one in inst] if inst else [[]])],
                            'lightmaps': [nd['lightmap'] or l for _, l, _, _ in inst] if inst else [nd['lightmap']],
                            'blend': at('OpbbBlendMode'), 'reflection': at('OpSeaReflection'),
                            'caster': at('OpbbShadowCaster'), 'receiver': at('OpbbShadowReceiver'),
                            'hide_in_events': at('OpEventNonDisplay'), 'broken': int(nd.get('broken', False)),
                            'pieces': nd.get('pieces')}
                    if prefix == 'screen/':   # not there at the start
                        place[prefix + mesh_name].update(broken=1, doors=[door for _, door in screens])
    if objects:
        report.append('placed objects: %d models at %d places' % (len(spots), sum(map(len, spots.values()))))
    # see-through parts: the drawing group says that and when, OpbbBlendMode 1 = added to the picture
    looks = {}   # material -> the ways its see-through parts are drawn ('mix', 'add', 'mix_screen', 'add_screen')
    for px, part in parts:
        for name, group in drawing_groups(part.srd).items():
            if px + name in place:
                pl = place[px + name]
                adds = pl['blend'] == 1
                pl['blend'] = 0
                if group.startswith('alpha'):
                    pl['blend'] = ('add' if adds else 'mix') + ('' if 'Hdr' in group else '_screen')
                    num = re.search(r'(\d+)$', group)
                    pl['layer'] = (0 if 'Hdr' in group else 100) + (int(num.group(1)) + 1 if num else 0)
        # The game draws the parts of alphaHdr once more at the end of every other see-through group of the model, now
        # on the finished colours (only stage 06 has both: its moon's light is laid over the picture five more times)
        mine = [place[px + name] for name in drawing_groups(part.srd) if px + name in place]
        later = sorted({pl['layer'] for pl in mine if str(pl['blend']).endswith('_screen')})
        for pl in mine:
            if later and pl['blend'] in ('mix', 'add'):
                pl['again'] = later
    for px, part in parts:
        for m in part.meshes:
            b = place.get(px + m['path'], {}).get('blend')
            if b:
                looks.setdefault(px + m['material'], set()).add(b)
                if place[px + m['path']].get('again'):
                    looks[px + m['material']].add(b + '_screen')
    sets_of = {px: coordinate_sets(part.srd) for px, part in parts}
    reads_set = {}   # material -> [(use of a picture, number of the coordinates its program reads it with)]
    both = {px + n for px, part in parts for n in two_sided(part.srd)}
    receiving = {px + m['material'] for px, part in parts for m in part.meshes
            if place.get(px + m['path'], {}).get('receiver')}
    own_params = {px: look_params.material_params(srd, part.srd) for px, part in parts}
    moves = {px: picture_moves(part.srd) for px, part in parts}
    used = {px + m['material'] for px, part in parts for m in part.meshes if not px or px + m['path'] in place}

    # materials -> shaders and texture bindings
    mats = {}
    named = tempfile.mkdtemp()   # one file per material and way of drawing; shared ones go to out/shaders at the end
    written_tex = {}   # file name -> the picture in it
    used_names = set()

    def texture_file(texname, part):
        fn = part.texture_files.get(texname) or texname
        key = fn if fn in tex.textures else os.path.splitext(fn)[0] if os.path.splitext(fn)[0] in tex.textures else None
        if key is None:
            return None
        outn = os.path.splitext(key)[0] + '.dds'
        if written_tex.get(outn, key) != key:   # stage 02 has demado_ami.bmp and demado_ami.tga
            outn = key.replace('.', '_') + '.dds'
        t = tex.textures[key]
        # Godot takes all smaller sizes or none, and whole_chain() can only complete block-compressed textures
        if 1 < t['mips'] < max(t['width'], t['height']).bit_length() and t['format'] in (1, 4):
            t['size'] = t['width'] * t['height'] * (4 if t['format'] == 1 else 2)
            t['mips'] = 1
            report.append('texture %s: uncompressed, top level only' % key)
        if outn not in written_tex:
            open(os.path.join(out, 'textures', outn), 'wb').write(look_params.whole_chain(tex.dds(key)))
            written_tex[outn] = key
            if key in screen_colours:
                srgb.add(os.path.splitext(outn)[0])
        return outn

    for prefix, part, key, m in [(px, part, k, v) for px, part in parts for k, v in part.materials.items()]:
        mname, full = key, prefix + key
        if full not in used:
            continue
        fname = full.replace(':', '').replace('/', '_')
        if fname.lower() in used_names:
            fname += '_%d' % len(used_names)   # Windows file names do not tell L001 from l001
        used_names.add(fname.lower())
        made_blend = None
        try:
            mp = own_params[prefix].get(mname)
            if mp is None:
                report.append('%s: no material values found' % mname)
            mp = dict(mp or {}, **moving_values(m['slots'], moves[prefix]))
            if b'VARIABLEVALUE00' in progs.get('opbb_shader_%s_%s.pcg' % (mname.replace(':', ''), variant),
                    (b'', b''))[1]:
                # stage 07: the game goes over to a second sky for a while
                look_params.OWN['VARIABLEVALUE00'] = 'm_mix'
                mp['VARIABLEVALUE00'] = 'vec4(0.0)'
            made = make_shader(mname, progs, variant, tmp, report, False, sun, params=mp, look=look)
            made_us = make_shader(mname, progs, 'us', tmp, [], False, sun, params=mp,
                    look=look) if made and full in receiving else None
            # An opaque program ends by packing the brightness into alpha (limit 63.75); a few broken-off bits have one
            # that does not although their group is empty: drawn see-through on the light values
            if made and made[1] and '63.75' not in made[0].split('void fragment')[1]:
                for one in part.meshes:
                    pl = place.get(prefix + one['path'])
                    if one['material'] == mname and pl and not pl['blend']:
                        pl['blend'], pl['layer'] = 'mix_solid', 0
                        looks.setdefault(full, set()).add('mix_solid')
            if made and full in looks:
                made_blend = {d: make_shader(mname, progs, 'us' if d == 'mix' and full in receiving else variant, tmp,
                        [], True, sun, params=mp, look=look, draw=d) for d in sorted(looks[full])}
                if made_blend.get('mix', made) is None:
                    report.append('%s: see-through without the fighters\' shadows, that program is missing' % mname)
                    made_blend['mix'] = make_shader(mname, progs, variant, tmp, [], True, sun, params=mp, look=look,
                            draw='mix')
        except (sc.ConvError, subprocess.CalledProcessError, ValueError, struct.error) as e:
            report.append('%s: shader failed: %s' % (mname, e))
            made = made_us = None
        slots = dict(m['slots'])
        binding, plain = {}, False
        if made:
            text, units, unit_sem = made
            reads_set[full] = [(x.group(1), int(x.group(2))) for x in (re.match(r'SPHINT_([A-Z]+\d)_TEXCOORD(\d)', q)
                    for q in unit_sem.values()) if x]
            open(os.path.join(named, fname + '.gdshader'), 'w').write(text)
            relit = make_shader(mname, progs, variant, tmp, [], False, sun, True)
            open(os.path.join(named, fname + '_new.gdshader'), 'w').write(relit[0])
            if made_us:
                open(os.path.join(named, fname + '_us.gdshader'), 'w').write(made_us[0])
            if made_blend:
                open(os.path.join(named, fname + '_blend_new.gdshader'),
                        'w').write(make_shader(mname, progs, variant, tmp, [], True, sun, True)[0])
                for d, one in made_blend.items():
                    open(os.path.join(named, fname + '_blend_' + d + '.gdshader'), 'w').write(one[0])
            for u in units:
                sem = unit_sem.get(u, '')
                mm = re.match(r'SPHINT_([A-Z]+\d)_TEXCOORD\d', sem)
                if mm and mm.group(1) in slots:
                    f = texture_file(slots[mm.group(1)], part)
                    if f:
                        binding['tex%d' % u] = f
                        continue
                # no file of its own: '*' and the use; the viewer puts the mesh's light map there (*TEXUNIT6, if it has
                # one) or plain grey
                binding['tex%d' % u] = '*' + sem
        else:
            c = slots.get('COLORMAP0')
            if c:
                binding['tex0'] = texture_file(c, part)
                plain = bool(binding['tex0'])
                for end in ('', '_new') if plain else ():
                    open(os.path.join(named, fname + end + '.gdshader'),
                            'w').write(plain_shader(mname, look, end == '_new'))
        for end in ('', '_us', '_new', '_blend_new', '_blend_mix', '_blend_add', '_blend_mix_solid',
                '_blend_mix_screen', '_blend_add_screen'):
            p = os.path.join(named, fname + end + '.gdshader')
            if made and os.path.isfile(p):
                text = open(p).read()
                for u, f in binding.items():
                    if f in FIGHT_PICTURES and not end.endswith('_new'):
                        text = fight_picture(text, u)
                open(p, 'w').write(look_params.set_colour_space(text, binding, srgb))
        # The plain file shows the front only (the game's rule). Extra files, both with two sides: name_two when some
        # meshes with this material show both, name_cast for rough copies that only cast a shadow (the game casts those
        # with their back faces only; here that lets light through under eaves).
        mine = [q for q in (prefix + one['path'] for one in part.meshes if one['material'] == mname) if not prefix
                or q in place]
        sides = {'cast' if place.get(q, {}).get('caster') == 2 else 'two' if q in both else 'one' for q in mine}
        for end in ('', '_us', '_new', '_blend_new', '_blend_mix', '_blend_add', '_blend_mix_solid',
                '_blend_mix_screen', '_blend_add_screen'):
            p = os.path.join(named, fname + end + '.gdshader')
            if (made or plain) and os.path.isfile(p):
                text = open(p).read()
                for kind in ('two', 'cast'):
                    if kind in sides:
                        open(p[:-9] + '_' + kind + '.gdshader', 'w').write(text)
                open(p, 'w').write(text.replace('cull_disabled', 'cull_back', 1))
                if 'one' not in sides:
                    os.remove(p)
        mats[full] = {'shader': ('shaders/' + fname + '.gdshader') if made or plain else None,
                       'shader_us': ('shaders/' + fname + '_us.gdshader') if made and made_us else None,
                       'shader_blend': ('shaders/' + fname + '_blend_%s.gdshader') if made_blend else None, 'textures': binding,
                       'values': look_params.own_values(mp) if made else {},
                       'lit': bool(made) and 'SPECULAR = 0.3' in relit[0],
                       # places for point lights in its program, see stage_lamps.gd
                       'light_slots': sum('light_pick.%s ' % i in made[0] for i in 'xy') if made else 0,
                       # a program that samples nothing writes one fixed colour: depth / stencil-only parts
                       'mask': bool(made) and not made[1]}

    shared = look_params.SharedShaders(os.path.join(out, 'shaders'))
    for fn in sorted(os.listdir(named)):
        shared.add(fn[:-9], open(os.path.join(named, fn)).read())
    shutil.rmtree(named)
    # name -> file, its numbers
    shader_files = {'shaders/%s.gdshader' % k: ['shaders/' + n, v] for k, (n, v) in shared.finish().items()}
    report.append(shared.report)

    # light maps: a mesh's node holds the hash of its light map's file name
    lmdir = os.path.join(src, '..', stem)
    lmf = lambda d, e: open(os.path.join(lmdir, stem + d, stem + '_lightmap_texture' + e), 'rb').read()
    lightmaps = {}
    try:
        lm = srd.Model(lmf('_m', '.srd'), b'', lmf('_v', '.srdv'))
        want = {h for p in place.values() for h in p['lightmaps']} - {0}
        for name in lm.textures:
            h = stage_tree.name_hash(name)
            if h in want:
                fn = 'lm_' + os.path.splitext(name)[0] + '.dds'
                open(os.path.join(out, 'textures', fn), 'wb').write(lm.dds(name))
                lightmaps[h] = fn
        for h in want - set(lightmaps):
            report.append('light map %08X: no texture with that name' % h)
    except OSError:
        report.append('no light map file')

    # the water's wave picture and program (stages with a sea)
    if look.get('water'):
        rd = lambda d, e: open(os.path.join(lmdir, stem + d, stem + '_sea00' + e), 'rb').read()
        sea = srd.Model(rd('_m', '.srd'), b'', rd('_v', '.srdv'))
        name = next(iter(sea.textures))
        open(os.path.join(out, 'textures', '_waves.dds'), 'wb').write(sea.dds(name))
        open(os.path.join(out, 'shaders', '_water.gdshader'), 'w').write(look_params.water_code(look))

    # the pictures for the screens behind doors; which one stands where is new in every match
    pictures = []
    for p in sorted(glob.glob(os.path.join(glob.escape(os.path.join(lmdir, stem + '_pictures')),
            '*.srd'))) if screens else ():
        one = srd.Model(open(p, 'rb').read(), b'', open(p + 'v', 'rb').read())
        for name in one.textures:
            pictures.append(os.path.splitext(name)[0] + '.dds')
            open(os.path.join(out, 'textures', pictures[-1]), 'wb').write(look_params.whole_chain(one.dds(name)))

    if screens:   # the screen model comes with an empty picture in that place
        full, unit = next((k, u) for k, m in mats.items() if k.startswith('screen/')
                for u, f in m['textures'].items() if f == 'g_gimmick_e00c.dds')
        screens = {'doors': [door for _, door in screens], 'pictures': pictures, 'material': full, 'texture': unit}

    # geometry
    geo = bytearray()
    # far_meshes: models only used at a distance. 'levels' of an instance = [number in 'distances' (-1 = always there),
    # 1 near + 2 middle + 4 far]
    meshes, far_meshes = [], []

    def put(values, n):
        at = len(geo)
        for v in values:
            geo.extend(struct.pack('<%df' % n, *(list(v) + [0.0] * n)[:n]))
        return at

    flip = lambda vs: [(-v[0],) + tuple(v[1:]) for v in vs]   # see mirror()
    for prefix, part, mesh in [(px, part, m) for px, part in parts for m in part.meshes]:
        full = prefix + mesh['path']
        if prefix and full not in place:
            continue
        if getattr(part, 'vtx_blocks', None) is None:
            part.vtx_blocks = {}
            for tag, d, sub in srd.blocks(part.srd):
                if tag == '$VTX':
                    res, name = srd.resource_info(sub)
                    part.vtx_blocks[name] = (d, res)
        vtx_blocks = part.vtx_blocks
        if mesh['vertices'] not in vtx_blocks:
            continue
        d, res = vtx_blocks[mesh['vertices']]
        count, attrs, faces = read_vtx(part, d, res)
        if not faces or (1, 0) not in attrs:
            continue
        rec = {'name': full, 'material': prefix + mesh['material'], 'count': count}
        pl = place.get(full, {})
        if not pl.get('instances') and pl.get('matrix') and any(abs(x - y) > 1e-5 for x, y in zip(pl['matrix'], IDENT)):
            rec['matrix'] = mirror(pl['matrix'])
        if not pl.get('instances') and pl.get('chains', [None])[0]:
            rec['chains'] = pl['chains']
        # hide_in_events: not used by the viewer, kept for reference
        for k in ('blend', 'layer', 'again', 'reflection', 'hide_in_events', 'caster', 'receiver', 'broken', 'pieces'):
            if pl.get(k):
                rec[k] = pl[k]
        if full in both:
            rec['two_sided'] = 1
        if mats.get(rec['material'], {}).get('light_slots'):
            rec['light_box'] = read_box(d)
        rec['position'] = put(flip(attrs[(1, 0)]), 3)
        if (2, 0) in attrs:
            rec['normal'] = put(flip(attrs[(2, 0)]), 3)
        if (5, 0) in attrs:
            rec['tangent'] = put([(-t[0], t[1], t[2], 1.0) for t in attrs[(5, 0)]], 4)
        if (6, 0) in attrs:
            rec['binormal'] = put(flip(attrs[(6, 0)]), 4)
        if (3, 0) in attrs:
            rec['color'] = put(attrs[(3, 0)], 4)
        if (3, 1) in attrs:   # a second vertex colour: baked light on parts without a light map
            rec['color1'] = put(attrs[(3, 1)], 4)
        for s, values in sorted(bound_sets(attrs, reads_set.get(rec['material'], []),
                sets_of[prefix][mesh['path']]).items()):
            rec['uv%d' % s] = put(values, 2)
        rec['index'] = len(geo)
        rec['index_count'] = 3 * len(faces)
        for f in faces:
            geo.extend(struct.pack('<3I', *f))
        reads = '*TEXUNIT6' in mats.get(rec['material'], {}).get('textures', {}).values()
        maps = [h if reads and h in lightmaps else 0 for h in pl.get('lightmaps', [0])]
        for h in sorted(set(maps)):   # one entry per light map, on the same geometry
            one = dict(rec)
            if h:
                one['lightmap'] = lightmaps[h]
            if not pl.get('instances'):
                meshes.append(one)
                continue
            doors = pl.get('doors') or [None] * len(maps)
            mine = [(mirror(q), v, n, c) for q, l, v, n, c in zip(pl['instances'], maps, pl['levels'], doors,
                    pl['chains']) if l == h]
            for close, into in ((True, meshes), (False, far_meshes)):
                some = [k for k in mine if bool(k[1][1] & 1) == close]
                if some:
                    into.append(dict(one, instances=[k[0] for k in some], levels=[k[1] for k in some]))
                    if any(k[3] for k in some):
                        into[-1]['chains'] = [k[3] for k in some]
                    if 'doors' in pl:
                        into[-1]['doors'] = [k[2] for k in some]
    for top, below, area in stage_layers.lift(meshes, mats, geo):
        report.append('in one plane, lifted 2 mm: %s on %s, %.1f m2' % (top, below, area))
    open(os.path.join(out, 'geometry.bin'), 'wb').write(geo)
    starts = places(src, stem)
    for l in lights:
        l['position'] = [-l['position'][0]] + list(l['position'][1:])
    mark_cutouts(os.path.join(out, 'textures'))
    # (in 'alpha' the game goes from far to near, which puts the moon before the clouds)
    for r in [r for r in meshes + far_meshes if 'again' in r]:
        for layer in r.pop('again'):
            meshes.append(dict(r, blend=r['blend'] + '_screen', layer=layer, first=int(layer != 100)))
    # the drawing order of the see-through parts: group, then mixed before added, then the file's order
    see = [r for r in meshes + far_meshes if 'blend' in r]
    for n, r in enumerate(sorted(see, key=lambda r: (r.pop('layer', 0), r.pop('first', 1),
            r['blend'].startswith('add')))):
        r['order'] = n
    object_boxes(meshes + far_meshes)
    data = {'stage': stem, 'materials': mats, 'shader_files': shader_files, 'meshes': meshes,
            'far_meshes': far_meshes, 'distances': distances, 'moves': motion.table, 'starts': starts, 'lights': lights, 'sun_dir': sun,
            'exposure': look.get('screen', {}).get('0', {}).get('exposure'), 'bloom': look_params.bloom(look),
            'god_ray': look_params.god_ray(look), 'lens_ray': look_params.lens_ray(look),
            'light': look_params.live_values(look, DEFAULTS, sun),
            'light_under_water': look_params.live_values_under_water(look),
            'tint_under_water': look_params.tint_under_water(look), 'water': look.get('water'),
            'screens': screens or None,
            'lamps': look_params.own_lamps(look) + look_params.torch_lamps(
                os.path.join(src, '..', stem, stem + '_m'), stem, fx['places']),
            # for the fighters; the stage's own shaders hold them. Only where the stage has no lamp of its own
            'effect_lamps': look.get('fx_lights', []) if len(look.get('lights', [])) < 3 else []}
    report.append('effects placed: %d' % fx_count)
    if os.path.exists(tmp):
        os.remove(tmp)
    open(os.path.join(out, 'report.txt'), 'w').write('\n'.join(report) + '\n')
    with open(scene + '.part', 'w') as f:
        json.dump(data, f, indent=1)
    os.replace(scene + '.part', scene)
    nshader = sum(1 for m in mats.values() if m['shader'])
    print('%s: %d meshes, %d materials (%d with game shaders), %d textures, %d report lines'
          % (stem, len(meshes), len(mats), nshader, len(written_tex), len(report)))


if __name__ == '__main__':
    main()
