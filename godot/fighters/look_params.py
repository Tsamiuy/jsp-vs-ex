"""What the game feeds its shaders, for stage_to_godot.py and fighter_to_godot.py.
Per material from the model file's own $MAT blocks, per stage from stage_look.json in the output folder (made by
stage_look.py). It also writes the parts of the shader text that belong to a stage: tone map, fog, water.
"look" is one stage's entry of stage_look.json, {} without one, or LIVE for fighters. look["screen"] holds the stage's
four sets of post-effects; only set "0" is used."""
import glob, hashlib, json, math, os, re, struct
import settings


def material_params(srd, blob):
    """material name -> {shader parameter name: Godot expression}"""
    out = {}
    for tag, d, sub in srd.blocks(blob):
        if tag != '$MAT':
            continue
        r = sub[16:16 + struct.unpack('>I', sub[4:8])[0]]
        names = [s.decode() for s in re.findall(rb'[\x20-\x7e]{2,}', r[struct.unpack('>I', r[12:16])[0]:])]
        at = {}
        for i in range(struct.unpack('>H', r[4:6])[0]):
            no, do, size = struct.unpack('>3I', r[16 + 16 * i:28 + 16 * i])
            if no < len(r) and do + size <= len(r):
                at[r[no:r.index(b'\0', no)].decode('latin1')] = r[do:do + size]
        if not names:
            continue
        f = lambda k, n, dflt: struct.unpack('>%df' % n, at[k][:4 * n]) if k in at else dflt
        v = lambda x: 'vec4(%.5f)' % x
        out[names[0]] = {
            'BACKDIFFUSECORRECTION': v(f('OpBackDiffuseCorrection', 1, (0.1,))[0]),
            'SPECULARINTENSITY': v(struct.unpack('>f', d[8:12])[0]),
            'SPECULARPOWER': v(struct.unpack('>f', d[12:16])[0]),
            'BINARYTHRESHOLD': v(f('OpBinaryThreshold', 1, (0.5,))[0]),
            'RIMLIGHTCOLOR': 'vec4(%.5f, %.5f, %.5f, %.5f)' % f('OpRimLightInfo', 4, (0, 0, 0, 0)),
            'SHADOWBRIGHTNESSPULLUPRATE': 'vec4(0.4)',   # the game puts 0.4 here, whatever the file says
        }
    return out


# The stage files also list a fog by view distance (z_fog), but the PC port's picture has none: measured at match start,
# the colours of far parts fit the running game without it and not with it. Set this to True to convert with it.
Z_FOG = False

# The numbers a material brings along are uniforms, so that materials with the same program can share one shader text.
# The viewer sets them from the material's entry "values" in scene.json / fighter.json.
OWN = {'BACKDIFFUSECORRECTION': 'm_back_diffuse', 'SPECULARINTENSITY': 'm_gloss', 'SPECULARPOWER': 'm_gloss_power',
       'BINARYTHRESHOLD': 'm_cut_below', 'RIMLIGHTCOLOR': 'm_rim'}


def own_values(params):
    """uniform name -> its numbers, for one material (params: one entry of material_params)"""
    n = {OWN[k]: [float(x) for x in re.findall(r'-?\d+\.\d+', v)] for k, v in (params or {}).items() if k in OWN}
    return {k: v * 4 if len(v) == 1 else v for k, v in n.items()}


class SharedShaders:
    """Shader files named after their text: materials whose programs are the same use one file, so Godot builds it once.
    Programs that differ only in numbers of their own share one too, those numbers become uniforms n_0, n_1 ...
    add() takes a file's text, finish() writes the files and names.txt (which materials each belongs to)."""
    NUM = re.compile(r'(?<![\w.])-?\d+\.\d+(?:e-?\d+)?')

    def __init__(self, folder):
        self.folder, self.texts = folder, {}

    def add(self, label, text):
        text = re.sub(r'^// J-Stars material.*\n', '', text, flags=re.M)
        self.texts[label] = re.sub(r'^(uniform sampler2D [^;]*;) // .*$', r'\1', text, flags=re.M)

    def finish(self, merge=True):
        """label -> (file name, {uniform: number}); merge=False keeps every program's own numbers in its text"""
        groups, out, names = {}, {}, {}
        for label, text in sorted(self.texts.items()):
            groups.setdefault(self.NUM.sub('#', text) if merge else text, []).append(label)
        for labels in groups.values():
            found = [list(self.NUM.finditer(self.texts[q])) for q in labels]
            rows = {}   # numbers that differ, one uniform for all places that differ alike
            for i, column in enumerate(zip(*[[m.group() for m in f] for f in found])):
                if len(set(column)) > 1:
                    rows.setdefault(column, []).append(i)
            text = self.texts[labels[0]]
            head = text.index('void vertex()') if 'void vertex()' in text else 0
            # a number outside the program: keep them apart
            if rows and any(found[0][i].start() < head for v in rows.values() for i in v):
                rows = None
            use = {i: 'n_%d' % n for n, v in enumerate((rows or {}).values()) for i in v}
            for k, q in enumerate(labels):
                text, values = self.texts[q], {}
                if use:
                    for i in sorted(use, reverse=True):
                        m = found[k][i]
                        text = text[:m.start()] + use[i] + text[m.end():]
                        values[use[i]] = float(m.group())
                    text = text.replace('void vertex()', ''.join('uniform float n_%d;\n' % n
                            for n in range(len(rows))) + 'void vertex()', 1)
                name = hashlib.sha1(text.encode()).hexdigest()[:12] + '.gdshader'
                if name not in names:
                    open(os.path.join(self.folder, name), 'w').write(text)
                names.setdefault(name, []).append(q)
                out[q] = (name, values)
        open(os.path.join(self.folder, 'names.txt'),
                'w').write('\n'.join('%s  %s' % (k, ' '.join(v)) for k, v in sorted(names.items())) + '\n')
        old = lambda v: [q for q in v if '_new' not in q]
        self.report = 'different shader texts: %d for %d files (without the new lighting %d for %d)' % (
            len(names), len(out), sum(bool(old(v)) for v in names.values()), sum(len(old(v)) for v in names.values()))
        return out


def stage_look(stage):
    """One stage's light values; {} when stage_look.py has not run: the stage then gets no fog, water, rays or glow."""
    p = os.path.join(settings.OUT, 'stage_look.json')
    return json.load(open(p)).get(stage.replace('map', ''), {}) if os.path.isfile(p) else {}


# Fighters are converted once and lit by any stage: with LIVE as their "look", their shaders get the uniforms of
# LIVE_CODE instead of one stage's numbers. live_values() gives the numbers (all but fill_dir, see fighter_light.gd),
# they are in each stage's scene.json under "light", and the viewer sets every one of them on the fighters. The lights
# of placed effects (stage 08) are not among them: fighters do not get those yet.
LIVE = {'live': True}
LIVE_CODE = """instance uniform vec3 fill_dir = vec3(0.766, 0.0, -0.643); // the way the fighter's own light travels, in the world
instance uniform vec3 fill_color = vec3(0.057, 0.0475, 0.0365); // its colour times its strength; attacks turn it up
uniform vec4 st_ambient; uniform vec4 st_sun; uniform vec4 st_shadow_color; uniform vec4 st_hsl_sky; uniform vec4 st_hsl_ground;
uniform vec4 st_shadow0 = vec4(0.00049, 0.00098, 21.804, 0.892); uniform vec4 st_shadow1 = vec4(0.00098, 0.00098, 143.273, 0.14864);
uniform vec4 st_point0_color; uniform vec3 st_point0_at; uniform vec4 st_point0_falloff = vec4(1.0, 0.0, 0.0, 1.0); uniform float st_point0_range = 1.0;
uniform vec4 st_point1_color; uniform vec3 st_point1_at; uniform vec4 st_point1_falloff = vec4(1.0, 0.0, 0.0, 1.0); uniform float st_point1_range = 1.0;
uniform float water_height = -1000000.0;
uniform float gamma = 2.2;
uniform float exposure_full = 7200.0;
uniform vec4 fog_curve; // height exponent, height, space exponent, start distance
uniform vec4 fog_amount; // density, most, sun angle, 1 = on
uniform vec3 fog_color; uniform vec3 fog_sun_color; uniform vec3 fog_sun_at = vec3(0.0, 1.0, 0.0);
uniform vec3 zfog_z = vec3(0.0, 1.0, 2.0); uniform vec3 zfog_share; uniform vec3 zfog_color; uniform vec2 zfog_mode; // 1 = on, 1 = curved
float fog_slope(float a, float dy) { float k = fog_curve.x; float x = k * dy; return exp(a) * (abs(x) < 0.001 ? -k * (1.0 + 0.5 * x) : (1.0 - exp(x)) / dy); }
vec3 fog_dim(vec3 c) {
	vec3 n = c / max(dot(c, vec3(0.2125, 0.7154, 0.0721)), 0.0001) * 0.25;
	return c * pow((1.0 - exp(-n * exposure)) / max(1.0 - exp(-n * exposure_full), vec3(0.000001)), vec3(1.0 / gamma));
}
vec4 fog_step(vec3 world, vec3 cam, float VIEW_Z) {   // as screen_code(), with the stage's numbers as uniforms
	vec3 d = world - cam; float len = max(length(d), 0.001); vec3 dir = d / len; vec4 f = vec4(0.0, 0.0, 0.0, 1.0);
	if (fog_amount.w > 0.5) {
		float a = cam.y * fog_curve.x + fog_curve.y;
		float amount = pow(len * len, fog_curve.z) * fog_slope(a, d.y) - pow(fog_curve.w * fog_curve.w, fog_curve.z) * fog_slope(a, dir.y * fog_curve.w);
		amount = clamp(amount * fog_amount.x, 0.0, fog_amount.y);
		float sun = clamp(dot(dir, normalize(fog_sun_at - cam)) + fog_amount.z, 0.0, 1.0);
		f = vec4(mix(fog_dim(fog_color), fog_dim(fog_sun_color), sun) * amount, 1.0 - amount);
	}
	if (zfog_mode.x > 0.5) {
		float z = clamp(-VIEW_Z, zfog_z.x, zfog_z.z); float b;
		if (zfog_mode.y < 0.5) {
			b = z < zfog_z.y ? mix(zfog_share.x, zfog_share.y, (z - zfog_z.x) / max(zfog_z.y - zfog_z.x, 0.0001)) : mix(zfog_share.y, zfog_share.z, (z - zfog_z.y) / max(zfog_z.z - zfog_z.y, 0.0001));
		} else {
			float A = zfog_z.x - 2.0 * zfog_z.y + zfog_z.z; float B = 2.0 * (zfog_z.y - zfog_z.x);
			float t = (-B + sqrt(max(B * B - 4.0 * A * (zfog_z.x - z), 0.0))) / (2.0 * A);
			b = clamp((1.0 - t) * (1.0 - t) * zfog_share.x + 2.0 * t * (1.0 - t) * zfog_share.y + t * t * zfog_share.z, 0.0, 1.0);
		}
		f = vec4(f.rgb * (1.0 - b) + zfog_color * b, f.a * (1.0 - b));
	}
	return f;
}""".split('\n')


def live_values(look, defaults, sun):
    """uniform name -> number or list, for one stage. defaults: stage_to_godot.DEFAULTS after use_lights()."""
    p = dict(defaults, **stage_params(look))
    num = lambda k: [float(x) for x in re.findall(r'-?\d+\.\d+(?:e-?\d+)?', p[k].split('vec4(', 1)[1])]
    # every value is always there, so that going from one stage to another leaves nothing behind (falloff power 0 would
    # give log2(0) * 0 = not a number outside a light's range, hence the 1)
    out = {k: [0.0] * 4 for k in ('st_shadow_color', 'st_hsl_sky', 'st_hsl_ground', 'st_point0_color',
            'st_point1_color', 'fog_curve', 'fog_amount')}
    out.update({'st_shadow0': [0.00049, 0.00098, 21.804, 0.892], 'st_shadow1': [0.00098, 0.00098, 143.273, 0.14864],
            'water_height': -1e6, 'gamma': 2.2, 'exposure_full': 7200.0, 'fog_color': [0.0] * 3,
            'fog_sun_color': [0.0] * 3, 'fog_sun_at': [0.0, 1.0, 0.0], 'zfog_z': [0.0, 1.0, 2.0],
            'zfog_share': [0.0] * 3, 'zfog_color': [0.0] * 3, 'zfog_mode': [0.0, 0.0]})
    for s in '01':
        out.update({'st_point%s_at' % s: [0.0] * 3, 'st_point%s_falloff' % s: [1.0, 0.0, 0.0, 1.0],
                'st_point%s_range' % s: 1.0})
    out.update({'sun_dir': list(sun), 'st_ambient': num('AMBIENTLIGHTCOLOR'), 'st_sun': num('DIRECTIONALLIGHTCOLOR')})
    if not look:
        return out
    out.update({'st_shadow_color': num('SHADOWCOLOR'), 'st_hsl_sky': num('HSL_SKY_COLOR'),
            'st_hsl_ground': num('HSL_GROUND_COLOR'), 'st_shadow0': num('SHADOWPARAM0'),
            'st_shadow1': num('SHADOWPARAM1')})
    for i, l in enumerate(two_lamps(look)):
        s = 'st_point%d_' % i
        out.update({s + 'color': [*l['color_x_intensity'], 0.0], s + 'at': [-l['position'][0], *l['position'][1:]],
                    s + 'falloff': list(l['attenuation']), s + 'range': l['range']})
    if look.get('water'):
        out['water_height'] = look['water']['height']
    s = look.get('screen', {}).get('0')
    if s:
        h, z = s['height_fog'], s['z_fog']
        out['gamma'] = gamma(look)
        out['exposure_full'] = min(s['exposure']['key'] / max(s['exposure']['offset'], 1e-4), 1e4)
        if h['on']:
            out.update({'fog_curve': [h['fog_height_exponent'], h['height'], h['space_curve_exponent'],
                    h['start_distance']], 'fog_amount': [h['density'], h['max_density'], (h['sun_angle'] - 60) / 60,
                    1.0], 'fog_color': list(h['fog_color']), 'fog_sun_color': list(h['sun_color']),
                    'fog_sun_at': [-h['sun_position'][0], *h['sun_position'][1:]]})
        if z['on'] and Z_FOG:
            out.update({'zfog_z': [q[0] for q in z['points']], 'zfog_share': [q[1] for q in z['points']],
                    'zfog_color': list(z['color']), 'zfog_mode': [1.0, 0.0 if z['mode'] == 'linear' else 1.0]})
    return out


def live_values_under_water(look):
    """What changes in live_values() while the camera is below the water; {} for a stage without such values."""
    s = under_water(look)
    if not s:
        return {}
    h = s['height_fog']
    return {'fog_curve': [h['fog_height_exponent'], h['height'], h['space_curve_exponent'], h['start_distance']],
            'fog_amount': [h['density'], h['max_density'], (h['sun_angle'] - 60) / 60, float(h['on'])],
            'fog_color': list(h['fog_color']), 'fog_sun_color': list(h['sun_color']),
            'fog_sun_at': [-h['sun_position'][0], *h['sun_position'][1:]]}


def gamma(look):
    """The stage's own brightness curve: 2.2, but 2.0 on stage 04 and 1.0 (none) on stage 06."""
    return look.get('screen', {}).get('0', {}).get('tone_map', {}).get('gamma', 2.2)


def two_lamps(look):
    """The point lights for the two slots of a program. With one lamp the game puts it in both, so it counts twice
    (saved frame of 11: 30 draws, same values in both slots)."""
    l = look['lights'][2:4]
    return l * 2 if len(l) == 1 else l


def stage_params(look):
    """The shader parameters that are the same for a whole stage."""
    if look.get('live'):
        out = {'SHADOWCOLOR': 'st_shadow_color', 'HSL_SKY_COLOR': 'st_hsl_sky', 'HSL_GROUND_COLOR': 'st_hsl_ground',
                'SHADOWPARAM0': 'st_shadow0', 'SHADOWPARAM1': 'st_shadow1', 'AMBIENTLIGHTCOLOR': 'st_ambient',
                'DIRECTIONALLIGHTCOLOR': 'st_sun'}
        for i in '01':
            out.update({'POINTLIGHT%sCOLOR' % i: 'st_point%s_color' % i,
                    'POINTLIGHT%sATTENUATION' % i: 'st_point%s_falloff' % i,
                    'POINTLIGHT%sRANGE' % i: 'vec4(st_point%s_range)' % i,
                    'POINTLIGHT%sPOSITION' % i: 'vec4((VIEW_MATRIX * vec4(st_point%s_at, 1.0)).xyz, 1.0)' % i})
        # a fighter's own second light: .57 .475 .365 (0x8BE5E8 in the game) times strength .1, fixed to the bone FACE
        # and turned 50 degrees (func_00026C18, func_00309160); an attack sets all of it anew. fighter_light.gd keeps
        # fill_dir and fill_color up to date
        out.update({'DIRECTIONALLIGHT1COLOR': 'vec4(fill_color, 1.0)',
                    'DIRECTIONALLIGHT1DIRECTION': 'vec4(normalize((VIEW_MATRIX * vec4(fill_dir, 0.0)).xyz), 0.0)'})
        return out
    if not look:
        return {}
    v4 = lambda c, w=0.0: 'vec4(%.5f, %.5f, %.5f, %.5f)' % (*c, w)
    # The far shadow box reaches 120 on stage 06 and 150 on all others; the game uses one of these two sets of numbers
    # for each size.
    far = max(abs(x) for x in look['shadow_far_box'])
    out = {'SHADOWCOLOR': v4(look['shadow_color']), 'HSL_SKY_COLOR': v4(look['hsl_sky']), 'HSL_GROUND_COLOR': v4(look['hsl_ground']),
           # texel size, distance where the fade to the next map (or to lit) starts, 1 / fade length
           'SHADOWPARAM0': 'vec4(0.00049, 0.00098, 29.99, 0.642)' if far < 130 else 'vec4(0.00049, 0.00098, 21.804, 0.892)',
           'SHADOWPARAM1': 'vec4(0.00098, 0.00098, 119.393, 0.17835)' if far < 130 else 'vec4(0.00098, 0.00098, 143.273, 0.14864)'}
    for i, l in enumerate(two_lamps(look)):
        p = 'POINTLIGHT%d' % i
        out[p + 'COLOR'] = v4(l['color_x_intensity'])
        out[p + 'POSITION'] = 'vec4((VIEW_MATRIX * vec4(%.4f, %.4f, %.4f, 1.0)).xyz, 1.0)' % (-l['position'][0],
                *l['position'][1:])   # X mirrored, see stage_to_godot.mirror
        out[p + 'ATTENUATION'] = 'vec4(%.5f, %.5f, %.5f, %.5f)' % tuple(l['attenuation'])
        out[p + 'RANGE'] = 'vec4(%.4f)' % l['range']
    # no lamp of its own: the lights of placed effects take both slots, see two_lamps()
    if look.get('fx_lights') and len(look['lights']) < 3:
        out.update({'POINTLIGHT0COLOR': 'fx_light_color()',
                'POINTLIGHT0ATTENUATION': 'vec4(0.1, 0.0, 0.001, %.4f)' % look['fx_lights'][0]['power'],
                'POINTLIGHT0POSITION': 'vec4((VIEW_MATRIX * vec4(fx_light_at((INV_VIEW_MATRIX * vec4(VERTEX, 1.0)).xyz), 1.0)).xyz, 1.0)',
                'POINTLIGHT0RANGE': 'vec4(%.4f)' % look['fx_lights'][0]['range']})
        out.update({k.replace('LIGHT0', 'LIGHT1'): v for k, v in out.items() if 'POINTLIGHT0' in k})
    return out


def effect_lights(effects):
    """Lights among a stage's placed effects (effects.json, parts of kind 0x800): only stage 08 has some, four alike.
    Checked in a saved frame of 08: colour = track 9 / 255 * strength / 128, range = track 8, fall-off 0.1 0 0.001."""
    out = []
    for q in effects['places']:
        for p in effects['layers'][q['effect']]:
            if p['kind'] & 0x800:
                c, spread = p['light'][0][1], p['light'][0][2]
                out.append({'at': q['matrix'][12:15], 'color': [v / 255 for v in c[:3]], 'strength': c[3] / 128,
                        'flicker': spread[3] / 128, 'every': p['light'][0][0],
                        'range': p['reach'][0][1][0] * p['grow'], 'power': p['reach'][0][1][1]})
    return out


def own_lamps(look):
    """The stage's own point lights in the form of lamps.gd, for stage_lamps.gd; X mirrored."""
    return [{'at': [-l['position'][0], *l['position'][1:]], 'range': l['range'], 'color': l['color_x_intensity'],
            'falloff': l['attenuation'], 'priority': l.get('priority', 0)}
            for l in (two_lamps(look) if look.get('lights') else ())]


def torch_lamps(folder, stem, places):
    """The flickering lamps over the fires of a stage (stage 06): one motion file mapNN_pLight_*.san each, with a key
    list per value. places: effects.json "places"; a lamp stands TORCH_UP above the fire nearest to it."""
    out = []
    for p in sorted(glob.glob(os.path.join(glob.escape(folder), stem + '_pLight_*.san'))):
        d = open(p, 'rb').read()
        word = lambda o: struct.unpack_from('>I', d, o)[0]
        keys = {}
        for o in range(0x20 + word(0x38), word(0x14) + 4, 4):   # number of the value << 24, keys, times, values
            n = (word(o) >> 24) - 0x40
            if word(o) & 0xffffff == 0 and 0 <= n < 10 and 0 < word(o + 4) < 1000 and word(o + 12) < word(0x38):
                keys[n] = [struct.unpack_from('>%df' % word(o + 4), d, 0x20 + word(o + i)) for i in (8, 12)]
        if not {0, 1, 2, 3, 9} <= set(keys):
            continue   # the lamps of mapNN_param_light.ld have files too, with nothing new in them
        x, y, z = struct.unpack_from('>3f', d, 0x80)
        at = min((q['matrix'][12:15] for q in places), key=lambda q: math.dist(q, (-x, y, z)), default=None)
        if at is None or math.dist(at, (-x, y, z)) > 2.0:
            continue
        one = lambda n: round(keys[n][1][0], 5) if n in keys else 0.0
        out.append({'at': [round(at[0], 4), round(at[1] + TORCH_UP, 4), round(at[2], 4)], 'range': one(9),
                'color': [one(0), one(1), one(2)], 'falloff': [one(n) for n in (4, 5, 6, 7)],
                'priority': 0x7fffffff,   # read in the running game: before every other light
                'flicker': [[round(v, 3) for v in q] for q in keys[3]]})
    return out


TORCH_UP = 0.375   # saved frame of 06, the same for all six


def effect_light_code(look):
    """The game gives each object the nearest light; here each dot takes it, the same thing while the lights stand
    far apart."""
    l = look.get('fx_lights')
    if not l:
        return []
    n = len(l)
    return ['const vec3 fx_lights[%d] = vec3[%d](%s);'
            % (n, n, ', '.join('vec3(%.4f, %.4f, %.4f)' % tuple(q['at'])
            for q in l)), 'vec3 fx_light_at(vec3 p) { vec3 b = fx_lights[0]; for (int i = 1; i < %d; i++) { if (distance(p, fx_lights[i]) < distance(p, b)) b = fx_lights[i]; } return b; }'
            % n,
            'vec4 fx_light_color() { return vec4(vec3(%.5f, %.5f, %.5f) * (%.5f + %.5f * fract(sin(floor(TIME / %.4f) * 12.9898) * 43758.5453)), 1.0); }'
            % (*l[0]['color'], l[0]['strength'], l[0]['flicker'], max(l[0]['every'], 0.01))]


def tint_under_water(look):
    """red, green, blue and strength of the colour laid over the finished picture (not over the health bars) while the
    camera is below the water; None without one. The strength is fixed in the game, at every depth."""
    s = under_water(look)
    return [int(s['underwater']['raw'][i:i + 2], 16) / 255 for i in (1, 3, 5)] + [80 / 255] if s else None


def under_water(look):
    """The stage's fourth set of screen values, which the game takes while the camera is below the water; None for a
    stage without one."""
    s = look.get('screen', {}).get('3')
    return s if s and look.get('water') and s.get('underwater', {}).get('on') else None


def height_fog_code(h, name):
    """GLSL: the height fog alone, with these numbers. rgb to add, a = what is left of the picture."""
    v3 = lambda c: 'vec3(%.6g, %.6g, %.6g)' % tuple(c)
    g = lambda x: '%.8f' % x
    k = g(h['fog_height_exponent'])
    return ['vec4 %s(vec3 d, float len, vec3 dir, vec3 cam) {' % name,
            '\tfloat a = cam.y * %s + %s;' % (k, g(h['height'])),
            '\tfloat amount = pow(len * len, %s) * fog_slope(a, d.y, %s) - pow(%s, %s) * fog_slope(a, dir.y * %s, %s);'
            % (g(h['space_curve_exponent']), k, g(h['start_distance'] ** 2), g(h['space_curve_exponent']),
            g(h['start_distance']), k),
            '\tamount = clamp(amount * %s, 0.0, %s);' % (g(h['density']), g(h['max_density'])),
            '\tfloat sun = clamp(dot(dir, normalize(%s - cam)) + %s, 0.0, 1.0);'
            % (v3((-h['sun_position'][0], *h['sun_position'][1:])), g((h['sun_angle'] - 60) / 60)),
            '\treturn vec4(mix(fog_dim(%s), fog_dim(%s), sun) * amount, 1.0 - amount);'
            % (v3(h['fog_color']), v3(h['sun_color'])), '}']


def screen_code(look):
    """GLSL: tone map, height fog and z fog as one step per pixel. finish() gives the final colour for ALBEDO."""
    s = look.get('screen', {}).get('0')
    head = [
            'uniform float exposure = 3.0; // key / (average brightness + offset); 0 = picture for measuring that average',
            'vec3 tone(vec3 c) {   // the game\'s own brightness step (its last full-screen program), before the 1 / 2.2',
            '\tif (exposure <= 0.0) { return c * 0.25; }',
            '\tfloat l = dot(c, vec3(0.2125, 0.7154, 0.0721)) * exposure;',
            '\treturn 1.0 - exp(-4.0 * c * (l / (l + 1.0)));', '}',
            'uniform bool screen_mix = false; // the viewer mixes screen colours as the game does and turns the picture back at the end',
            'vec3 to_linear(vec3 c) { return screen_mix ? c : mix(pow((c + 0.055) / 1.055, vec3(2.4)), c / 12.92, lessThan(c, vec3(0.04045))); }']
    if look.get('live'):
        return head + LIVE_CODE + FINISH
    head = head + ['const float gamma = %.4f;' % gamma(look)] + effect_light_code(look)
    if not s:
        return head + [
                'vec4 fog_step(vec3 world, vec3 cam, float VIEW_Z) { return vec4(0.0, 0.0, 0.0, 1.0); }'] + FINISH
    h, z = s['height_fog'], s['z_fog']
    v3 = lambda c: 'vec3(%.6g, %.6g, %.6g)' % tuple(c)
    g = lambda x: '%.8f' % x
    t = head + [
        'uniform float fog_on = 1.0;',
        # (e^(a) - e^(a + k * dy)) / dy, also right when dy is close to 0
        'float fog_slope(float a, float dy, float k) { float x = k * dy; return exp(a) * (abs(x) < 0.001 ? -k * (1.0 + 0.5 * x) : (1.0 - exp(x)) / dy); }',
        'vec3 fog_dim(vec3 c) {   // the game dims a fog colour by the current exposure',
        '\tvec3 n = c / max(dot(c, vec3(0.2125, 0.7154, 0.0721)), 0.0001) * 0.25;',
        '\tfloat full = %s;' % g(min(s['exposure']['key'] / max(s['exposure']['offset'], 1e-4), 1e4)),
        '\treturn c * pow((1.0 - exp(-n * exposure)) / max(1.0 - exp(-n * full), vec3(0.000001)), vec3(1.0 / gamma));', '}']
    below = under_water(look)
    if below and not below['height_fog']['on']:   # the smaller stages of 2 Players have none there either
        below = None
    if h['on']:
        t += height_fog_code(h, 'height_fog')
    if below:
        t += height_fog_code(below['height_fog'], 'height_fog_under_water')
    t += [
            'vec4 fog_step(vec3 world, vec3 cam) {   // rgb to add, a = what is left of the picture; screen colours, after the tone map',
            '\tvec3 d = world - cam; float len = max(length(d), 0.001); vec3 dir = d / len; vec4 f = vec4(0.0, 0.0, 0.0, 1.0);']
    if h['on']:
        t.append('\tf = height_fog(d, len, dir, cam);')
    if below:
        t.append('\tif (cam.y < %.4f) { f = height_fog_under_water(d, len, dir, cam); }' % look['water']['height'])
    if z['on'] and Z_FOG:
        (x0, y0), (x1, y1), (x2, y2) = z['points']
        t.append('\tfloat z = clamp(-(VIEW_Z), %s, %s); float b;' % (g(x0), g(x2)))
        if z['mode'] == 'linear':
            t.append('\tb = z < %s ? mix(%s, %s, (z - %s) / %s) : mix(%s, %s, (z - %s) / %s);'
                     % (g(x1), g(y0), g(y1), g(x0), g(max(x1 - x0, 1e-4)), g(y1), g(y2), g(x1), g(max(x2 - x1, 1e-4))))
        else:
            A, B = x0 - 2 * x1 + x2, 2 * (x1 - x0)
            t.append('\tfloat t = (-(%s) + sqrt(max(%s - 4.0 * %s * (%s - z), 0.0))) / %s;'
                    % (g(B), g(B * B), g(A), g(x0), g(2 * A)))
            t.append('\tb = clamp((1.0 - t) * (1.0 - t) * %s + 2.0 * t * (1.0 - t) * %s + t * t * %s, 0.0, 1.0);'
                    % (g(y0), g(y1), g(y2)))
        t.append('\tf = vec4(f.rgb * (1.0 - b) + %s * b, f.a * (1.0 - b));' % v3(z['color']))
    t += ['\treturn mix(vec4(0.0, 0.0, 0.0, 1.0), f, fog_on);', '}']
    return [l.replace('fog_step(vec3 world, vec3 cam)', 'fog_step(vec3 world, vec3 cam, float VIEW_Z)')
            for l in t] + FINISH


# Two layer bits of a camera's cull mask tell the shaders what it draws (stage_view.gd). RAW_BIT is cleared for every
# camera that wants light values (average brightness, glow, the water's two pictures), MIRROR_BIT only for the one that
# draws the reflection in the water. The main camera has both set.
RAW_BIT, MIRROR_BIT = '(1u << 19u)', '(1u << 18u)'


def fog_expression(look):
    """Fog for this pixel; a = -1 asks finish() for the plain light value (the pictures the water samples)."""
    f = 'fog_step((INV_VIEW_MATRIX * vec4(VERTEX, 1.0)).xyz, INV_VIEW_MATRIX[3].xyz, VERTEX.z)'
    return '(CAMERA_VISIBLE_LAYERS & %s) == 0u ? vec4(0.0, 0.0, 0.0, -1.0) : %s' % (RAW_BIT, f)


def water_clip(look):
    """The mirrored picture has nothing from below the water."""
    if look.get('live'):
        return [
                '\tif (!IN_SHADOW_PASS && (CAMERA_VISIBLE_LAYERS & %s) == 0u && (INV_VIEW_MATRIX * vec4(VERTEX, 1.0)).y < water_height) { discard; }'
                % MIRROR_BIT]
    if not look.get('water'):
        return []
    return [
            '\tif (!IN_SHADOW_PASS && (CAMERA_VISIBLE_LAYERS & %s) == 0u && (INV_VIEW_MATRIX * vec4(VERTEX, 1.0)).y < %.4f) { discard; }'
            % (MIRROR_BIT, look['water']['height'])]


def water_code(look):
    """The game's water program (op_pixel_shader_map_sea) on a flat 1600 x 1600 sheet at `height`."""
    w = look['water']
    v = lambda c: 'vec%d(%s)' % (len(c), ', '.join('%.6f' % x for x in c))
    lines = ['shader_type spatial;', 'render_mode unshaded, cull_disabled, fog_disabled;'] + screen_code(look) + [
            'uniform sampler2D waves : filter_linear_mipmap_anisotropic, repeat_enable;',
            'uniform sampler2D refraction : filter_linear, repeat_disable; // the scene without the water, light value / 4',
            'uniform sampler2D reflection : filter_linear, repeat_disable; // seen from below the water, upside down',
            'uniform float steps = 0.0; // game frames (30 a second) since the start', 'varying vec3 world;',
            'void vertex() { world = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz; }',
            '// the sheet\'s own axes in the game: u = -Y, v = Z of the texture value, X is mirrored here',
            'vec3 wave(vec2 uv) { vec3 n = texture(waves, uv).xyz * 2.0 - 1.0; return normalize(vec3(n.y, n.z, n.x)); }',
            'void fragment() {', '\tvec2 uv = vec2(800.0 - world.x, world.z - 800.0) / 1000.0;',
            '\tvec3 n = normalize(mix(wave(uv * %s + fract(%s * steps)), wave(uv * %s + fract(%s * steps)), %.4f));'
            % (v(w['g_vTiling']), v(w['g_vAnim']), v(w['g_vTiling2']), v(w['g_vAnim2']), w['g_fBlend']),
            '\tvec2 at = SCREEN_UV + vec2(-n.x, n.z) * %.5f;' % w['g_fDistStr'],
            '\tvec3 V = normalize(INV_VIEW_MATRIX[3].xyz - world);',
            '\tfloat f = mix(%.4f, 1.0, pow(1.0 - clamp(V.y, 0.0, 1.0), %.4f));'
            % (w['g_fReflectAmount'], w['g_fFresnelPower']),
            ] + ([] if look.get('two_views') else [
            '\tif (V.y < 0.0) { f = 0.0; }   // from below only the world above, there is no mirror picture then',
            ]) + [   # with two pictures on the screen the game does mirror there, which makes the surface dark
            '\tvec3 L = normalize(%s);' % v([-w['g_vSpecDir_raw'][0], *w['g_vSpecDir_raw'][1:]]),
            '\tvec3 R = normalize(2.0 * max(dot(n, L), 0.0) * n - L);',
            '\tfloat spec = pow(clamp(dot(R, V), 0.0, 1.0), %.3f);' % w['g_fSpecPower'],
            '\tvec3 c = mix(texture(refraction, at).rgb, texture(reflection, vec2(at.x, 1.0 - at.y)).rgb, f) * 4.0;',
            '\tc = c * %s + spec * %s;' % (v(w['g_vWaterColor']), v(w['g_vSpecColor'])),
            '\tALBEDO = finish(c, (CAMERA_VISIBLE_LAYERS & (1u << 19u)) == 0u ? vec4(0.0, 0.0, 0.0, -1.0) : fog_step(world, INV_VIEW_MATRIX[3].xyz, VERTEX.z));   // raw light for the glow picture',
            '}']
    return '\n'.join(lines) + '\n'


FINISH = ['vec3 finish(vec3 c, vec4 fog) {',
          '\tif (fog.a < 0.0) { return c * 0.25; }',
          '\tvec3 t = tone(c);',
          '\tif (exposure <= 0.0) { return t; }',
          '\treturn to_linear(clamp(pow(t, vec3(1.0 / gamma)) * fog.a + fog.rgb, vec3(0.0), vec3(1.0)));', '}']


# The step back: from the finished picture on the screen to the light behind it, for what the game adds before its
# brightness curve.
LIGHT_OF = """uniform sampler2D screen : hint_screen_texture, filter_nearest;
vec3 light_of(vec3 d, vec4 fog) {
	if (fog.a < 0.0) { return d * 4.0; }
	vec3 t = screen_mix ? pow(clamp((d - fog.rgb) / max(fog.a, 0.01), vec3(0.0), vec3(0.995)), vec3(gamma))
			: clamp(d, vec3(0.0), vec3(0.995));
	vec3 q = -log(1.0 - t); float k = dot(q, vec3(0.2125, 0.7154, 0.0721)) * exposure * 0.25;
	float l = 0.5 * (k + sqrt(k * k + 4.0 * k));
	return l > 0.0001 ? q * (l + 1.0) / (4.0 * l) : vec3(0.0);
}""".split('\n')


def screen_colours(srd, blob):
    """Names of the textures the game stores in screen colours (sRGB): flag 0x10 in $TXR. Light maps, normal maps,
    gloss and transparency maps never have it."""
    return {srd.resource_info(sub)[1] for tag, d, sub in srd.blocks(blob) if tag == '$TXR' and d[4] & 0x10}


def set_colour_space(text, binding, srgb_files):
    """Make the sampler hints of a written shader follow that flag. binding: texN -> file name without folder."""
    def fix(m):
        on = os.path.splitext(binding.get(m.group(1), ''))[0] in srgb_files
        return 'uniform sampler2D %s : %s%s;' % (m.group(1), m.group(2).replace(', source_color', ''),
                ', source_color' if on else '')
    return re.sub(r'uniform sampler2D (tex\d+) : ([^;]*);', fix, text)


def bloom(look):
    """The game's glow: colour * (brightness - threshold), blurred three times in a row, added to the finished
    picture."""
    s = look.get('screen', {}).get('0')
    if not s or not s['bloom']['on']:
        return None
    r = [float(x) for x in s['bloom']['raw'].split()]
    # strength and blur read from saved frames of the running game (stages 04 and 06): each blur adds a third, and
    # the three passes blur by nearly the same amount, whatever the file's first three numbers say. blur = variance in
    # pixels of a 320 x 180 picture.
    return {'threshold': s['exposure']['bright_threshold'], 'blur': [1.9, 1.8, 1.7],
            'strength': [x / 3.0 for x in r[4:7]]}


def god_ray(look):
    """The game's sun rays (Postprocess GodRays, func_005508A8): bright places smeared away from the sun in five
    short steps."""
    s = look.get('screen', {}).get('0')
    if not s or not s['god_ray']['on']:
        return None
    r = [float(x) if x[0] != '#' else 0.0 for x in s['god_ray']['raw'].split()]
    return {'sun': [-r[0], r[1], r[2]], 'weight': r[4], 'exposure': r[5], 'decay': r[6], 'density': r[7],
            'fade': r[11:13]}


def lens_ray(look):
    """The game's lens rays (Postprocess LensGodray, func_00556C60 / func_00555AA8): the open sky as one colour,
    smeared towards the sun."""
    s = look.get('screen', {}).get('0')
    if not s or not s.get('lens_god_ray', {}).get('on'):
        return None
    w = s['lens_god_ray']['raw'].split()
    c = bytes.fromhex(w[4][1:]) if w[4][0] == '#' else struct.pack('>f', float(w[4]))
    r = [float(x) if x[0] != '#' else 0.0 for x in w]
    return {'sun': [-r[0], r[1], r[2]], 'color': [x / 255 for x in c[:3]], 'mix': r[5], 'power': r[6],
            'strength': r[7], 'fade': r[8:10], 'fade_power': r[10], 'passes': r[13:16], 'spread': r[16]}


def whole_chain(dds):
    """A block-compressed .dds whose smaller sizes (mipmaps) stop early, continued down to 1x1. The game's textures
    often stop after 6; Godot takes all or none, and with none far surfaces sparkle. A missing size takes every
    second block of the one before it."""
    h, w = struct.unpack('<II', dds[12:20])
    have, full = struct.unpack('<I', dds[28:32])[0], max(w, h).bit_length()
    if have <= 1 or have >= full or dds[84:88] == bytes(4):
        return dds
    size = 8 if dds[84:88] == b'DXT1' else 16
    blocks = lambda n: (max(1, ((w >> n) + 3) // 4), max(1, ((h >> n) + 3) // 4))
    at = 128 + sum(a * b * size for a, b in map(blocks, range(have - 1)))
    bw, bh = blocks(have - 1)
    last, out = dds[at:at + bw * bh * size], [dds[:28], struct.pack('<I', full), dds[32:at + bw * bh * size]]
    for n in range(have, full):
        nw, nh = blocks(n)
        last = b''.join(last[(min(y * bh // nh, bh - 1) * bw + min(x * bw // nw, bw - 1)) * size:][:size]
                        for y in range(nh) for x in range(nw))
        bw, bh = nw, nh
        out.append(last)
    return b''.join(out)
