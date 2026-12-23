"""Light values of all stages, from the game's own files: exposure, fog, bloom, rays, tone map, lamps, shadow colour, water.
    python stage_look.py --disc DIR      DIR = the game disc or its folder (the one that holds PS3_GAME)
Writes stage_look.json into the output folder; stage_to_godot.py reads it. The archives are only read."""
import argparse, glob, json, os, struct, sys
import common
from common import jsarc, settings

r5 = lambda x: float('%.6g' % x)
fl = lambda b, o, n: [r5(x) for x in struct.unpack_from('>%df' % n, b, o)]
rgb = lambda b: [r5(x / 255) for x in b[:3]]
WATER = (('height', 0x80, 1), ('g_fDistStr', 0x84, 1), ('g_vWaterColor', 0x88, 3), ('g_fSpecPower', 0x94, 1), ('g_vSpecDir_raw', 0x98, 3),
         ('g_fBlend', 0xA4, 1), ('g_vTiling', 0xA8, 2), ('g_vAnim', 0xB0, 2), ('g_vTiling2', 0xB8, 2), ('g_vAnim2', 0xC0, 2),
         ('g_vSpecColor', 0xC8, 3), ('g_fReflectAmount', 0xD4, 1), ('g_fFresnelPower', 0xD8, 1))


def post_effects(b):
    """a post-effect file: six numbers, then records (type -> on, values)"""
    records, o, head = {}, 0x70, 0x60 if b[0x55] > 3 else 0x50
    for _ in range(b[0x56]):
        kind, size, on = struct.unpack_from('>3I', b, o + 0x40)
        records.setdefault(kind, (on, b[o + head:o + head + size])); o += head + size
    return struct.unpack_from('>6f', b, 0x58), records


def words(b):
    """a record as text, one number per word"""
    out = []
    for i in range(0, len(b) // 4 * 4, 4):
        u, f = struct.unpack_from('>I', b, i)[0], struct.unpack_from('>f', b, i)[0]
        out.append('0' if u == 0 else '%.4g' % f if 1e-6 < abs(f) < 1e7 else '#%08X' % u)
    return ' '.join(out)


def screen(after_map, after_parts):
    h, a = post_effects(after_map); b = post_effects(after_parts)[1]; o = {}
    o['exposure'] = dict(offset=r5(h[0]), bright_threshold=r5(h[1]), key=r5(h[2]), fixed_luminance=r5(h[3]), fixed_key=r5(h[4]),
                         auto='exposure = key / max(log_average_luminance + offset, 0.0001)', fixed_exposure=r5(h[4] / max(h[3] + h[0], 1e-4)))
    on, x = a[4]
    o['height_fog'] = dict(zip(('height', 'start_distance', 'space_curve_exponent', 'fog_height_exponent', 'density', 'max_density'), fl(x, 0, 6)),
                           on=on, fog_color=rgb(x[24:27]), word_1c=struct.unpack_from('>I', x, 28)[0], sun_position=fl(x, 32, 3),
                           sun_angle=fl(x, 44, 1)[0], sun_color=rgb(x[48:51]))
    on, x = a[10]
    o['z_fog'] = dict(on=on, mode=['linear', 'bezier'][struct.unpack_from('>I', x, 0)[0]], points=[fl(x, 4 + 8 * i, 2) for i in range(3)], color=rgb(x[28:31]))
    o['depth_of_field'] = dict(on=a[7][0], raw=words(a[7][1]))
    o['tone_map'] = dict(on=a[3][0], exposure_scale=fl(a[3][1], 0, 1)[0], gamma=fl(a[3][1], 4, 1)[0])
    for kind, name in ((0, 'bloom'), (5, 'god_ray'), (6, 'glare'), (8, 'ssao'), (9, 'underwater'), (11, 'lens_god_ray')):
        o[name] = dict(on=b[kind][0], raw=words(b[kind][1]))
    return o


def lamps(b):
    out = []
    for o in range(16, len(b) - 143, 144):
        c, power = fl(b, o, 3), fl(b, o + 0x64, 1)[0]
        out.append(dict(type=struct.unpack_from('>I', b, o + 0x60)[0], color=c, intensity=power, color_x_intensity=[r5(x * power) for x in c],
                        rotation=fl(b, o + 16, 3), position=fl(b, o + 32, 3), range=fl(b, o + 0x74, 1)[0], attenuation=fl(b, o + 0x40, 4)))
    return out


def game_archive(disc):
    """the archive with the post-effect files is not part of the installed game data, only on the disc"""
    for d in ('PS3_GAME/USRDIR/data/PS3', 'USRDIR/data/PS3', 'data/PS3', '.'):
        if os.path.isfile(os.path.join(disc, d, 'partition_op_game_ps3.cpk')): return os.path.join(disc, d)
    sys.exit('partition_op_game_ps3.cpk not found in "%s": mount the disc image, or give the folder that holds PS3_GAME' % disc)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--disc', required=True)
    folder = game_archive(p.parse_args().disc)
    installed, jsarc.BASE = jsarc.BASE, folder
    game = jsarc.Cpk('game'); jsarc.BASE = installed
    pack = next((n for n in game.toc if n.lower().endswith('game_resident_all_m.pak')), None) or sys.exit('game_resident_ALL_m.pak is not in the archive')
    effects = {os.path.basename(n): b for n, b in game.files(pack)}
    sky = {os.path.basename(n): b for n, b in jsarc.Cpk('battle').files('battle/resident/battle_resident_ALL_m.pak')}['character_hsl_param_PS3.dat']
    maps, out = jsarc.Cpk('map'), {}
    for i, st in enumerate(common.STAGES):
        F = {os.path.basename(n): b for n, b in maps.files('map/battle_map/map%s_param_m.pak' % st)}
        d, r = F['map%s_param.dat' % st], sky[16 + 12 * i:28 + 12 * i]
        e = dict(hsl_sky=rgb(r[0:3]), hsl_ground=rgb(r[4:7]), hsl_on=r[11] & 1, shadow_color=fl(d, 0x20, 3), shadow_near_box=fl(d, 0x44, 6),
                 shadow_far_box=fl(d, 0x68, 6), lights=lamps(F['map%s_param_light.ld' % st]))
        if i in (0, 4): e['water'] = {k: fl(d, o, n) if n > 1 else fl(d, o, 1)[0] for k, o, n in WATER}
        e['screen'] = {}
        for v in range(4):
            find = lambda what: next(b for n, b in effects.items() if n.startswith('pp_map%03d_%03d_' % (i, v)) and what in n)
            e['screen'][str(v)] = screen(find('map&'), find('part'))
        out[st] = e
    path = os.path.join(settings.OUT, 'stage_look.json'); json.dump(out, open(path, 'w'), indent=1)
    print(len(out), 'stages ->', path)


if __name__ == '__main__': main()
