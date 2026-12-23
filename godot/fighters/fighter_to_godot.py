# J-Stars fighter -> Godot shaders made from the fighter's own programs, for the .glb files build_models.py made.
#   python fighter_to_godot.py MODEL OUT_FOLDER   (MODEL = .glb name without the ending, 006_madara_1, or only 006 for the first model)
# Second models too, textures found as fighter_reader.py does.
# Run share_fighter_shaders.py afterwards.
# Writes OUT/fighter.json (material -> shader, textures), OUT/shaders, OUT/textures.
import glob, json, os, sys
import settings
import stage_to_godot as s
srd = s.srd
num, out = sys.argv[1], sys.argv[2]
if num.isdigit():
    num = [f for f in sorted(glob.glob(os.path.join(settings.DATA, num, num + '_*_01p_PS3.srd'))) if '_1_01p' not in f][0]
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
for c in (base + '_texture', base[:-10] + '_01p_PS3_texture', base[:-10] + '_01p_PS3') if '_1_01p' in base else (base + '_texture',):
    if not tex.textures and os.path.isfile(c + '.srd'):
        tex = srd.Model(open(c + '.srd', 'rb').read(), b'', open(c + '.srdv', 'rb').read())
progs = s.programs(rd('_shader.srd'))
for d in ('shaders', 'textures'):
    os.makedirs(os.path.join(out, d), exist_ok=True)
sun = (0.3, -0.8, 0.5)   # light, fog, shadow and brightness are uniforms; the viewer sets them from the stage's scene.json ("light")
mats, report, done = {}, [], set()
shared = s.look_params.SharedShaders(os.path.join(out, 'shaders'))
srgb = {os.path.splitext(n)[0] for n in s.look_params.screen_colours(srd, tex.srd)}
own = s.look_params.material_params(srd, model.srd)
look = s.look_params.LIVE
for name, m in model.materials.items():
    entry = {'textures': {}}
    for suffix, relight in (('', False), ('_new', True)):
        made = s.make_shader(name, progs, 'fu' if relight else 'us', os.path.join(out, '_t.bin'), report, False, sun, relight, own.get(name), look)
        if not made:
            break
        # mirrored .glb files (scale +1): the program makes the side vector as cross(T, N) * w, pointing up
        # the picture like the file's own binormal; with Godot's generated tangents that needs the other sign
        turned = made[0].replace('BINORMAL) < 0.0 ? -1.0 : 1.0', 'BINORMAL) < 0.0 ? 1.0 : -1.0')
        assert turned != made[0] or 'TANGENT' not in made[0], name
        made = (turned,) + tuple(made[1:])
        entry['shader' + suffix] = made[0]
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
    for k in ('shader', 'shader_new'):
        shared.add(name + k[6:], s.look_params.set_colour_space(entry[k], entry['textures'], srgb))
    entry['values'] = s.look_params.own_values(own.get(name))
    mats[name] = entry
if os.path.isfile(os.path.join(out, '_t.bin')):
    os.remove(os.path.join(out, '_t.bin'))
files = shared.finish(merge=False)   # share_fighter_shaders.py then joins those of all fighters
for name, entry in mats.items():
    for k in ('shader', 'shader_new'):
        entry[k] = 'shaders/' + files[name + k[6:]][0]
report.append(shared.report)
s.mark_cutouts(os.path.join(out, 'textures'))
json.dump({'materials': mats}, open(os.path.join(out, 'fighter.json'), 'w'), indent=1)
open(os.path.join(out, 'report.txt'), 'w').write('\n'.join(report))
print(num, len(mats), 'materials', len(done), 'textures', sum(v.startswith('*') for e in mats.values() for v in e['textures'].values()), 'unbound')
