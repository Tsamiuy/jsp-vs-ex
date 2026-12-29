# J-Stars fighter -> Godot shaders made from the fighter's own programs, for the .glb files build_models.py made.
# python fighter_to_godot.py MODEL OUT_FOLDER (MODEL = .glb name without the ending, 006_madara_1, or only 006 for the
# first model)
# Second models too, textures found as fighter_reader.py does.
# Run share_fighter_shaders.py afterwards.
# Writes OUT/fighter.json (material -> shader, textures), OUT/shaders, OUT/textures.
import glob, json, os, sys
import settings
import stage_to_godot as s
srd = s.srd
num, out = sys.argv[1], sys.argv[2]
if num.isdigit():
    num = [f for f in sorted(glob.glob(os.path.join(settings.DATA, num, num + '_*_01p_PS3.srd')))
            if '_1_01p' not in f][0]
    num = os.path.basename(num)[:-len('_01p_PS3.srd')]
base = os.path.join(settings.DATA, num[:3], num + '_01p_PS3')
rd = lambda e: open(base + e, 'rb').read() if os.path.isfile(base + e) else b''
model = srd.Model(rd('.srd'), rd('.srdi'), rd('.srdv'))
lists = {}   # $TXI: u8 picture count at +0x0C, name offsets (u32 each) from +0x10; several = eye / face expressions
for tag, d, sub in srd.blocks(model.srd):
    if tag == '$TXI':
        n = srd.resource_info(sub)[1]
        lists[n] = [srd.cstring(d, o) for o in s.struct.unpack('>%dI' % d[12], d[16:16 + 4 * d[12]])]
        model.texture_files[n] = lists[n][0]
tex = model
for c in (base + '_texture', base[:-10] + '_01p_PS3_texture',
        base[:-10] + '_01p_PS3') if '_1_01p' in base else (base + '_texture',):
    if not tex.textures and os.path.isfile(c + '.srd'):
        tex = srd.Model(open(c + '.srd', 'rb').read(), b'', open(c + '.srdv', 'rb').read())


def material_numbers(blob, wanted, form):
    """material name -> what its property "wanted" holds, read as the struct format "form"; without it: no entry.
    OpFrameEventIndex = the number the game's colour files name the material by (none = only what recolours all);
    OpCharaTransformInfo = for each of the fighter's four forms how much of the second picture is mixed in"""
    found = {}
    for tag, d, sub in srd.blocks(blob):
        if tag != '$MAT':
            continue
        r = sub[16:16 + s.struct.unpack('>I', sub[4:8])[0]]
        name = s.re.findall(rb'[\x20-\x7e]{2,}', r[s.struct.unpack('>I', r[12:16])[0]:])
        for i in range(s.struct.unpack('>H', r[4:6])[0]):
            no, do, size = s.struct.unpack('>3I', r[16 + 16 * i:28 + 16 * i])
            if name and no < len(r) and do + size <= len(r) and r[no:r.index(b'\0', no)] == wanted:
                found[name[0].decode()] = s.struct.unpack(form, r[do:do + s.struct.calcsize(form)])
    return found


def in_light_picture(text):
    """A see-through part that the game draws before its brightness step is mixed with the light behind it, not with the
    finished picture: the shader works that light out from the screen, mixes, and does the step for both. The light
    picture keeps colour / (4 * alpha), and what is mixed in leaves that alpha as it is; "behind" = the alpha it has
    there (1 on a stage, less where only a background colour is drawn)."""
    def once(t, old, new):
        assert t.count(old) == 1, old
        return t.replace(old, new)
    text = once(text, 'varying vec3 in_shade;', """uniform sampler2D screen : hint_screen_texture, filter_nearest;
uniform float behind = 1.0;
varying vec4 seen;
vec3 light_of(vec3 d, vec4 fog) {
	if (fog.a < 0.0) { return d * 4.0; }
	vec3 t = screen_mix ? pow(clamp((d - fog.rgb) / max(fog.a, 0.01), vec3(0.0), vec3(0.995)), vec3(gamma))
			: clamp(d, vec3(0.0), vec3(0.995));
	vec3 q = -log(1.0 - t); float k = dot(q, vec3(0.2125, 0.7154, 0.0721)) * exposure * 0.25;
	float l = 0.5 * (k + sqrt(k * k + 4.0 * k));
	return l > 0.0001 ? q * (l + 1.0) / (4.0 * l) : vec3(0.0);
}
varying vec3 in_shade;""")
    text = once(text, '\tALPHA = both[1].a;', """	seen = vec4(light_of(textureLod(screen, SCREEN_UV, 0.0).rgb, fog_left), both[1].a);
	ALPHA = 1.0;""")
    return once(text, 'finish(mix(in_shade, in_sun, lit_share), fog_left)',
            'finish((seen.rgb * behind * (1.0 - seen.a) + mix(in_shade, in_sun, lit_share) * seen.a)'
            ' / max(behind, 0.01), fog_left)')


progs = s.programs(rd('_shader.srd'))
for d in ('shaders', 'textures'):
    os.makedirs(os.path.join(out, d), exist_ok=True)
# light, fog, shadow and brightness are uniforms; the viewer sets them from the stage's scene.json ("light")
sun = (0.3, -0.8, 0.5)
mats, report, done = {}, [], set()
SHADERS = 'shader', 'shader_new', 'shader_see'   # as the game draws it, for the new lighting, for see-through meshes
shared = s.look_params.SharedShaders(os.path.join(out, 'shaders'))
srgb = {os.path.splitext(n)[0] for n in s.look_params.screen_colours(srd, tex.srd)}
own = s.look_params.material_params(srd, model.srd)
# The game's colour files change a material while it plays (live/colours.gd): the colour it is multiplied with is a
# value of its own then (m_tint, 1 = as it is) instead of a number in the shader text.
s.look_params.OWN['ADJUSTMENT_COLOR'] = 'm_tint'
for values in own.values():
    values['ADJUSTMENT_COLOR'] = 'vec4(1.00000)'
groups = material_numbers(model.srd, b'OpFrameEventIndex', '>i')
# A material with two pictures of the skin (veins, wrinkles) shows more of the other one in some forms of the fighter
s.look_params.OWN['VARIABLEVALUE00'] = 'm_mix'
mixes = material_numbers(model.srd, b'OpCharaTransformInfo', '>4f')
for name in mixes:
    if name in own:
        own[name]['VARIABLEVALUE00'] = 'vec4(%.5f)' % mixes[name][0]
see, both_sides = s.see_through(model.srd), s.two_sided(model.srd)
look = s.look_params.LIVE
for name, m in model.materials.items():
    entry = {'textures': {}}
    for suffix, relight in (('', False), ('_new', True)):
        made = s.make_shader(name, progs, 'fu' if relight else 'us', os.path.join(out, '_t.bin'), report, False, sun,
                relight, own.get(name), look)
        if not made:
            break
        # The game's program makes the side vector as cross(T, N) * w, pointing up the picture like the file's own
        # binormal. The .glb files are mirrored (mirror_glb.py), so with the tangents Godot works out itself it needs
        # the other sign.
        turned = made[0].replace('BINORMAL) < 0.0 ? -1.0 : 1.0', 'BINORMAL) < 0.0 ? 1.0 : -1.0')
        assert turned != made[0] or 'TANGENT' not in made[0], name
        made = (turned,) + tuple(made[1:])
        entry['shader' + suffix] = made[0]
    # Glasses, wings, writing, clouds: the game draws these meshes see-through, most of them on the finished picture.
    # One material can have solid meshes too, so they are listed: mesh -> its place in the order, casts a shadow
    mine = {one['path']: see[one['path']] for one in model.meshes if one['material'] == name and one['path'] in see}
    if mine and 'shader' in entry:
        way, _, _, receives = next(iter(mine.values()))
        assert all(v[0] == way and v[3] == receives for v in mine.values()), name
        one = s.make_shader(name, progs, 'us' if receives else 'fu', os.path.join(out, '_t.bin'), report, True, sun,
                False, own.get(name), look, way)[0]
        one = one.replace('BINORMAL) < 0.0 ? -1.0 : 1.0', 'BINORMAL) < 0.0 ? 1.0 : -1.0')
        if not any(p in both_sides for p in mine):
            one = one.replace('cull_disabled', 'cull_back', 1)
        entry['shader_see'] = in_light_picture(one) if way == 'mix' else one
        entry['see_through'] = {p: {'order': v[1], 'casts': v[2]} for p, v in mine.items()}
        entry['on_screen'] = 'screen' in way   # drawn after the brightness step
    if 'shader' not in entry:
        print('  NOSHADER', name, m.get('shader'), list(m))
        continue
    slots = dict(m['slots'])
    for u in made[1]:
        sem = made[2].get(u, '')
        slot = sem.replace('SPHINT_', '').rsplit('_TEXCOORD', 1)[0]
        tn = model.texture_files.get(slots.get(slot), slots.get(slot))
        key = next((k for k in (tn, os.path.splitext(tn or '')[0]) if k in tex.textures), None)
        if not key:
            entry['textures']['tex%d' % u] = '*' + sem
            print('  UNBOUND', name, 'tex%d' % u, sem, 'wants', tn, 'slots', slots)
            continue
        series = lists.get(slots.get(slot), [])
        fn = os.path.splitext(key)[0] + '.dds'
        if len(series) > 1:
            entry.setdefault('series', {})['tex%d' % u] = [os.path.splitext(x)[0] + '.dds' for x in series]
        for key in [key] + [x for x in series[1:] if x in tex.textures]:
            fn2 = os.path.splitext(key)[0] + '.dds'
            if fn2 not in done:
                t = tex.textures[key]
                open(os.path.join(out, 'textures', fn2), 'wb').write(s.look_params.whole_chain(tex.dds(key)))
                done.add(fn2)
        entry['textures']['tex%d' % u] = fn
    for k in SHADERS:
        if k not in entry:
            continue
        shared.add(name + k[6:], s.look_params.set_colour_space(entry[k], entry['textures'], srgb))
    entry['values'] = s.look_params.own_values(own.get(name))
    if groups.get(name, (-1,))[0] != -1:
        entry['event'] = groups[name][0]
    if len(set(mixes.get(name, ()))) > 1:
        entry['form_mix'] = mixes[name]
    mats[name] = entry
# What an attack lays over the fighter it hits (Hancock's stone): the first picture of the attacker's own file for that.
# The others are how it comes and goes and are not used
ability = os.path.join(settings.DATA, num[:3], num + '_01p_PS3_ability.srd')
if os.path.isfile(ability):
    laid = srd.Model(open(ability, 'rb').read(), b'', open(ability + 'v', 'rb').read())
    first = next(iter(laid.textures))
    open(os.path.join(out, 'textures', os.path.splitext(first)[0] + '.dds'), 'wb').write(
            s.look_params.whole_chain(laid.dds(first)))
if os.path.isfile(os.path.join(out, '_t.bin')):
    os.remove(os.path.join(out, '_t.bin'))
files = shared.finish(merge=False)   # share_fighter_shaders.py then joins those of all fighters
for name, entry in mats.items():
    for k in SHADERS:
        if k not in entry:
            continue
        entry[k] = 'shaders/' + files[name + k[6:]][0]
report.append(shared.report)
s.mark_cutouts(os.path.join(out, 'textures'))
json.dump({'materials': mats}, open(os.path.join(out, 'fighter.json'), 'w'), indent=1)
open(os.path.join(out, 'report.txt'), 'w').write('\n'.join(report))
print(num, len(mats), 'materials', len(done), 'textures',
        sum(v.startswith('*') for e in mats.values() for v in e['textures'].values()), 'unbound')
