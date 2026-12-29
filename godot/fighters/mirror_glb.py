"""Used by build_models.py: a .glb file with X negated (the game's X axis points the
other way than Godot's). Mirrors positions, normals, tangents, morph targets, node places, inverse binds, movement and
rotation curves, and turns the triangle order round. The input is only read; every output is checked by turn()."""
import json, struct
import numpy as np

CT = {5120: 'i1', 5121: 'u1', 5122: '<i2', 5123: '<u2', 5125: '<u4', 5126: '<f4'}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}
SIGN = {'vec': [-1, 1, 1], 'tangent': [-1, 1, 1, -1], 'quat': [1, -1, -1, 1],
        'mat': [-1 if (i % 4 == 0) != (i < 4) else 1 for i in range(16)]}   # both sides: S * M * S


def load(path):
    d = open(path, 'rb').read()
    n = struct.unpack('<I', d[12:16])[0]
    return json.loads(d[20:20 + n]), bytearray(d[20 + n + 8:])


def view(doc, blob, i):
    a = doc['accessors'][i]
    bv = doc['bufferViews'][a['bufferView']]
    assert 'sparse' not in a, 'sparse accessor'
    dt = np.dtype(CT[a['componentType']])
    k = NC[a['type']]
    at = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
    step = bv.get('byteStride', dt.itemsize * k)
    return np.ndarray((a['count'], k), dt, blob, at, (step, dt.itemsize))


def mirror(doc, blob):
    uses = {}   # accessor -> {op: [(holder, key)]}
    def use(holder, key, op):
        uses.setdefault(holder[key], {}).setdefault(op, []).append((holder, key))
    for m in doc.get('meshes', []):
        for p in m['primitives']:
            assert p.get('mode', 4) == 4, 'not triangles'
            for group in [p['attributes']] + p.get('targets', []):
                for sem in group:
                    use(group, sem, 'tangent' if sem == 'TANGENT' and group is p['attributes'] else
                        'vec' if sem in ('POSITION', 'NORMAL', 'TANGENT') else 'same')
            assert 'indices' in p, 'no index list'
            use(p, 'indices', 'tri')
    for s in doc.get('skins', []):
        use(s, 'inverseBindMatrices', 'mat')
    for a in doc.get('animations', []):
        path = {}
        for c in a['channels']:
            op = {'translation': 'vec', 'rotation': 'quat'}.get(c['target']['path'], 'same')
            assert path.setdefault(c['sampler'], op) == op
        for i, s in enumerate(a['samplers']):
            use(s, 'input', 'same')
            use(s, 'output', path[i])
    todo = []
    for acc, ops in uses.items():   # numbers shared by e.g. a movement and a size curve: each use gets its own copy
        for n, (op, where) in enumerate(ops.items()):
            i = acc
            if n:
                raw = np.array(view(doc, blob, acc)).tobytes()
                while len(blob) % 4:
                    blob.append(0)
                doc['bufferViews'].append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': len(raw)})
                blob.extend(raw)
                doc['accessors'].append({**{k: v for k, v in doc['accessors'][acc].items() if k != 'byteOffset'},
                                         'bufferView': len(doc['bufferViews']) - 1})
                i = len(doc['accessors']) - 1
                for h, k in where:
                    h[k] = i
            todo.append((i, op))
    for i, op in todo:
        if op == 'same':
            continue
        v = view(doc, blob, i)
        a = doc['accessors'][i]
        if op == 'tri':
            assert a['count'] % 3 == 0
            t = np.array(v).reshape(-1, 3)
            v[:] = t[:, [0, 2, 1]].reshape(-1, 1)
        else:
            assert a['componentType'] == 5126, 'not float'
            v[:] = np.array(v) * np.array(SIGN[op], 'f4')
            if 'min' in a:
                a['min'] = [float(x) for x in v.min(0)]
                a['max'] = [float(x) for x in v.max(0)]
    for n in doc['nodes']:
        for key, op in (('translation', 'vec'), ('rotation', 'quat'), ('matrix', 'mat')):
            if key in n:
                n[key] = [x * s for x, s in zip(n[key], SIGN[op])]


def world(doc):
    def local(n):
        if 'matrix' in n:
            return np.array(n['matrix'], 'f8').reshape(4, 4).T
        x, y, z, w = n.get('rotation', [0, 0, 0, 1])
        m = np.eye(4)
        m[:3, :3] = np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)], [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                              [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]]) * np.array(n.get('scale', [1, 1, 1]))
        m[:3, 3] = n.get('translation', [0, 0, 0])
        return m
    out, kids = {}, {c for n in doc['nodes'] for c in n.get('children', [])}
    def go(i, m):
        out[i] = m @ local(doc['nodes'][i])
        for c in doc['nodes'][i].get('children', []):
            go(c, out[i])
    for i in range(len(doc['nodes'])):
        if i not in kids:
            go(i, np.eye(4))
    return out


def skinned(doc, blob):
    """Every vertex in the rest pose, in the world, plus the triangles' normals against the vertex normals."""
    w, pts, agree, total = world(doc), [], 0, 0
    for i, n in enumerate(doc['nodes']):
        if 'mesh' not in n:
            continue
        for p in doc['meshes'][n['mesh']]['primitives']:
            A = p['attributes']
            P = np.c_[np.array(view(doc, blob, A['POSITION']), 'f8'), np.ones(doc['accessors'][A['POSITION']]['count'])]
            if 'skin' in n and 'JOINTS_0' in A:
                s = doc['skins'][n['skin']]
                ib = np.array(view(doc, blob, s['inverseBindMatrices']), 'f8').reshape(-1, 4, 4).transpose(0, 2, 1)
                J = np.stack([w[j] for j in s['joints']]) @ ib
                j, wt = np.array(view(doc, blob, A['JOINTS_0'])), np.array(view(doc, blob, A['WEIGHTS_0']), 'f8')
                assert doc['accessors'][A['WEIGHTS_0']]['componentType'] == 5126
                q = np.einsum('vk,vkab,vb->va', wt, J[j], P)
            else:
                q = P @ w[i].T
            pts.append(q[:, :3])
            if 'NORMAL' in A:
                t = np.array(view(doc, blob, p['indices'])).reshape(-1, 3)
                N = np.array(view(doc, blob, A['NORMAL']), 'f8')
                f = np.cross(P[t[:, 1], :3] - P[t[:, 0], :3], P[t[:, 2], :3] - P[t[:, 0], :3])
                d = (f * N[t].sum(1)).sum(1)
                agree += (d > 0).sum()
                total += (d != 0).sum()
    return np.concatenate(pts) if pts else np.zeros((0, 3)), agree, total


def write(path, doc, blob):
    while len(blob) % 4:
        blob.append(0)
    doc['buffers'][0]['byteLength'] = len(blob)
    h = json.dumps(doc, separators=(',', ':')).encode()
    h += b' ' * (-len(h) % 4)
    with open(path, 'wb') as f:
        f.write(struct.pack('<4sII', b'glTF', 2, 28 + len(h) + len(blob)) + struct.pack('<I4s', len(h), b'JSON') + h)
        f.write(struct.pack('<I4s', len(blob), b'BIN\0') + blob)


def turn(src, dst):
    """src -> dst, turned round and checked: (good, one line about the check)"""
    doc, blob = load(src)
    a, ok0, n0 = skinned(doc, blob)
    mirror(doc, blob)
    write(dst, doc, blob)
    doc, blob = load(dst)
    b, ok1, n1 = skinned(doc, blob)
    err = float(np.abs(a * [-1, 1, 1] - b).max()) if len(a) else 0.0
    return err < 1e-3 and (ok0, n0) == (ok1,
            n1), '%d points, largest error %.6f, faces agreeing with normals %d -> %d of %d' % (len(a), err, ok0, ok1,
            n1)
