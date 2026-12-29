"""Takes stages out of the game's map archive (only read).
    python unpack_stage.py [NN ...]      00 to 11, default all
Writes data/stages/mapNN/mapNN_<part>/ (every file), mapNN_2p/ (what can break in the smaller stage of 2 Players),
mapNN_pictures/ (stage 11: for the screens behind its doors) and data/stages/stageNN/ (the files the converter starts
from). The smaller stage as a whole goes to mapNN_2p/ and stageNNp/ in the same way."""
import os, sys
import common
from common import jsarc

# the files stage_to_godot.py is started with; the rest it finds in mapNN by itself
FIRST = {'m': ('.srd', '_texture.srd', '_shader.srd'), 'v': ('.srdv', '_texture.srdv')}


def write(folder, name, b):
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, name), 'wb') as f:
        f.write(b)


def whole(stem, start, cpk):
    """every file of one stage, and those the converter starts from into the folder start"""
    count = 0
    for part in ('m', 'i', 'v', 'param_m'):
        name = 'map/battle_map/%s_%s.pak' % (stem, part)
        if part == 'i' and name not in cpk.toc:   # the smaller stages have none
            continue
        if name not in cpk.toc:
            sys.exit('%s is not in the map archive' % name)
        d = cpk.get(name)
        # an empty part has no archive in it
        if d[:4] != b'STPK':
            continue
        for path, b in jsarc.walk(d):
            base = os.path.basename(path)
            write(os.path.join(common.PACKED, stem, '%s_%s' % (stem, part)), base, b)
            count += 1
            if base in [stem + e for e in FIRST.get(part, ())]:
                write(os.path.join(common.PACKED, start), base, b)
    return count


def unpack(st, cpk):
    stem = 'map' + st
    count = whole(stem, 'stage' + st, cpk)
    if st in common.SMALLER:
        count += whole(stem + '_2p', 'stage%sp' % st, cpk)
    for part in ('m', 'param_m'):   # 2 Players: only the table of breaking parts and the models with breakable pieces
        name = 'map/battle_map/%s_2p_%s.pak' % (stem, part)
        d = cpk.get(name) if name in cpk.toc else b''
        for path, b in jsarc.walk(d) if d[:4] == b'STPK' else ():
            base = os.path.basename(path)
            if '_param_sct' in base or base.endswith('.srd') and b'OpMapBreakObject' in b:
                write(os.path.join(common.PACKED, stem, stem + '_2p'), base, b)
                count += 1
    for k in range(1, 100):   # one picture an archive, its files in both parts have the same cut-off name
        for part, end in (('m', '.srd'), ('v', '.srdv')):
            name = 'map/battle_map_gimmick/%s_gimmick_%03d_%s.pak' % (stem, k, part)
            if name not in cpk.toc:
                return count
            b = next(b for _, b in jsarc.walk(cpk.get(name)))
            write(os.path.join(common.PACKED, stem, stem + '_pictures'), '%03d%s' % (k, end), b)
            count += 1
    return count


if __name__ == '__main__':
    archive = jsarc.Cpk('map')
    for st in sys.argv[1:] or common.STAGES:
        print('stage', st, unpack(st, archive), 'files', flush=True)
