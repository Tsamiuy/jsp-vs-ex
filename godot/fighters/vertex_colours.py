"""blender -b -P vertex_colours.py -- [NNN ...]: puts the vertex colours of the game's files back into
models/MODEL.glb, after build_models.py and fighter_shaders.py (Blender's Python has the numpy it needs). The way over
Blender loses them. Only materials whose own program reads them get them: such a program mixes two textures by them
(the rock and sand of a meteor, the two layers of a cloud). A model that has them already stays as it is."""
import glob, json, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import settings as S   # noqa: E402
sys.path.insert(0, S.SPINDLE)
import mirror_glb, stage_to_godot   # noqa: E402
from spindle.formats.jstars import srd   # noqa: E402


def readers(model):
    """names of the model's materials whose program reads the colour"""
    folder = os.path.join(S.FIGHTERS, model)
    try:
        with open(os.path.join(folder, 'fighter.json'), encoding='utf-8') as f:
            materials = json.load(f)['materials']
    except FileNotFoundError:
        return set()
    out = set()
    for name, m in materials.items():
        with open(os.path.join(folder, m['shader']), encoding='utf-8') as f:
            if 'col0' in f.read().partition('void fragment')[2]:
                out.add(name)
    return out


def colours(stem, wanted):
    """mesh path -> (places, texture places, colours) as the game's file has them, X mirrored"""
    data = []
    for end in ('.srd', '.srdi', '.srdv'):
        try:
            with open(stem + end, 'rb') as f:
                data.append(f.read())
        except FileNotFoundError:   # a model whose pictures all stand in the first two files has no third one
            data.append(b'')
    model = srd.Model(*data)
    paths = {m['vertices']: m['path'] for m in model.meshes if m['material'] in wanted}
    out = {}
    for tag, d, sub in srd.blocks(data[0]):
        if tag != '$VTX':
            continue
        resources, name = srd.resource_info(sub)
        if name in paths:
            _, attrs, _ = stage_to_godot.read_vtx(model, d, resources)
            if (3, 0) in attrs:
                out[paths[name]] = (np.array(attrs[1, 0], 'f4')[:, :3] * [-1, 1, 1], np.array(attrs[4, 0], 'f4')[:, :2],
                                    np.array(attrs[3, 0], 'f4'))
    return out


def add(model, wanted):
    path = os.path.join(S.MODELS, model + '.glb')
    doc, blob = mirror_glb.load(path)
    have = colours(os.path.join(S.DATA, model[:3], model + '_01p_PS3'), wanted)
    done = []
    for node in doc['nodes']:
        for p in doc['meshes'][node['mesh']]['primitives'] if 'mesh' in node else []:
            a, material = p['attributes'], doc['materials'][p['material']]['name'] if 'material' in p else ''
            if material not in wanted or 'COLOR_0' in a:
                continue
            at, uv = (np.array(mirror_glb.view(doc, blob, a[k])) for k in ('POSITION', 'TEXCOORD_0'))
            # the names differ (Blender cuts long ones), so the mesh is found by its corners: place and texture place
            # of every one must be there
            for name, (places, uvs, values) in have.items():
                far = np.abs(at[:, None] - places[None]).max(2) + np.abs(uv[:, None] - uvs[None]).max(2)
                if far.min(1).max() < 1e-3:
                    break
            else:
                raise ValueError('%s: no mesh of the game fits %s' % (model, material))
            v = values[far.argmin(1)].astype('<f4')
            while len(blob) % 4:
                blob.append(0)
            doc['bufferViews'].append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': v.nbytes})
            blob.extend(v.tobytes())
            doc['accessors'].append({'bufferView': len(doc['bufferViews']) - 1, 'componentType': 5126,
                                     'count': len(v), 'type': 'VEC4'})
            a['COLOR_0'] = len(doc['accessors']) - 1
            done.append('%s: %d points, red %.2f to %.2f' % (name, len(v), v[:, 0].min(), v[:, 0].max()))
    if done:
        mirror_glb.write(path + '.new', doc, blob)
        os.replace(path + '.new', path)
    return done


if __name__ == '__main__':
    numbers = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    for path in sorted(glob.glob(os.path.join(glob.escape(S.MODELS), '*.glb'))):
        model = os.path.basename(path)[:-4]
        wanted = readers(model) if not numbers or model[:3] in numbers else None
        for line in add(model, wanted) if wanted else []:
            print(model, line, flush=True)
