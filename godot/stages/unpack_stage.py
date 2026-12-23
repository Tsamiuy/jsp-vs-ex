"""Takes stages out of the game's map archive (only read).
    python unpack_stage.py [NN ...]      00 to 11, default all
Writes data/stages/mapNN/mapNN_<part>/ (every file) and data/stages/stageNN/ (the files the converter starts from)."""
import os, sys
import common
from common import jsarc

FIRST = {'m': ('.srd', '_texture.srd', '_shader.srd'), 'v': ('.srdv', '_texture.srdv')}


def write(folder, name, b):
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, name), 'wb') as f: f.write(b)


def unpack(st, cpk):
    stem, count = 'map' + st, 0
    for part in ('m', 'i', 'v', 'param_m'):
        name = 'map/battle_map/%s_%s.pak' % (stem, part)
        if name not in cpk.toc: sys.exit('%s is not in the map archive' % name)
        d = cpk.get(name)
        if d[:4] != b'STPK': continue      # an empty part
        for path, b in jsarc.walk(d):
            base = os.path.basename(path)
            write(os.path.join(common.PACKED, stem, '%s_%s' % (stem, part)), base, b); count += 1
            if base in [stem + e for e in FIRST.get(part, ())]: write(os.path.join(common.PACKED, 'stage' + st), base, b)
    return count


if __name__ == '__main__':
    archive = jsarc.Cpk('map')
    for st in sys.argv[1:] or common.STAGES: print('stage', st, unpack(st, archive), 'files', flush=True)
