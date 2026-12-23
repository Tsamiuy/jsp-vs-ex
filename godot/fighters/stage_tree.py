# The $TRE blocks of a J-Stars stage: nodes (name, depth, matrix), the meshes on them and their named attributes.
import struct


def rsi_data(sub):
    return sub[16:16 + struct.unpack('>I', sub[4:8])[0]]


def cstr(b, at):
    return b[at:b.index(b'\0', at)].decode('latin1')


def name_hash(text):
    """The game's name hash (also used for layout panes): h = 1, then h = (h + c) * 0x89."""
    h = 1
    for c in text.encode('latin1'):
        h = ((h + c) * 0x89) & 0xFFFFFFFF
    return h


def attributes(sub):
    r = rsi_data(sub)
    out = {}
    for i in range(struct.unpack('>H', r[4:6])[0]):
        nm, off, size = struct.unpack('>III', r[16 + 16 * i:28 + 16 * i])
        out[cstr(r, nm)] = r[off:off + size]
    return out


def per_node(raw, n):
    """An attribute with a fixed size per node."""
    k = len(raw) // n
    return [struct.unpack('>%dI' % (k // 4), raw[k * i:k * i + k]) for i in range(n)]


def counted(raw):
    """An attribute stored as count, then count words, per node (OpbbLighMapData)."""
    v, out, k = struct.unpack('>%dI' % (len(raw) // 4), raw), [], 0
    while k < len(v):
        out.append(v[k + 1:k + 1 + v[k]])
        k += 1 + v[k]
    return out


def break_links(raw, n):
    """OpMapBreakObject: per node 0, or type, id, three words, count of next, count of previous, then the name hashes
    of those pieces (what breaking this one sets off, and what sets this one off). Fits all 1132 models exactly."""
    v, out, k = struct.unpack('>%dI' % (len(raw) // 4), raw[:len(raw) // 4 * 4]), [], 0
    for _ in range(n):
        if v[k] == 0:
            out.append(None)
            k += 1
            continue
        nx, pv = v[k + 5], v[k + 6]
        out.append((v[k], set(v[k + 7:k + 7 + nx]), set(v[k + 7 + nx:k + 7 + nx + pv])))
        k += 7 + nx + pv
    return out


def mark_broken(nodes, links):
    """nodes[i]['broken'] = a piece that is only there after another one broke, with everything under it.
    Kinds of pieces: 1 = the whole version, gone at the first hit; 2 = the remains; 3 = a part that can break itself.
    A part of kind 3 is hidden at the start only if a piece of kind 1 brings it (the damaged version of a wall); parts set
    off by other parts of kind 3 (the eaves and curtains of a house) stand there from the start."""
    if len(links) != len(nodes):
        return
    root = nodes[0]['name'][1:]
    by_hash = {}
    for i, nd in enumerate(nodes):
        short = nd['name'].split('|', 2)[-1]
        for text in (short, root + '|' + short):
            by_hash[name_hash(text)] = i
    # copies of a model can name their pieces after a model that is not in the file. The hash runs letter by letter and can be
    # turned back, so every pair (hash, piece) gives the hash of that model name: the one most pairs agree on is it
    back, votes = pow(0x89, -1, 1 << 32), {}
    lost = {h for ln in links if ln for h in ln[1] | ln[2] if h not in by_hash}
    for i, nd in enumerate(nodes):
        if links[i]:
            for h in lost:
                p = h
                for c in reversed(nd['name'].split('|', 2)[-1].encode('latin1')):
                    p = (p * back - c) & 0xFFFFFFFF
                votes.setdefault(p, {})[h] = i
    for found in sorted(votes.values(), key=len, reverse=True)[:1]:
        if len(found) > 1:
            by_hash.update(found)
    # what is left: pieces of kind 1 are never set off by anything, so a cause nobody sets off is one, if the model has them
    kinds = {ln[0] for ln in links if ln}
    set_off = {h for ln in links if ln for h in ln[1]}
    loose = any(ln and ln[0] == 3 and not ln[2] for ln in links)

    def first(h):
        if h in set_off:   # also when the turned-back name found a wrong piece for it
            return False
        if h in by_hash and links[by_hash[h]]:
            return links[by_hash[h]][0] == 1
        return 1 in kinds and not loose and h not in set_off

    for i, nd in enumerate(nodes):
        ln, up = links[i], nd['parent']
        hidden = bool(ln) and (ln[0] == 2 or ln[0] == 3 and any(first(h) for h in ln[2]))
        nd['broken'] = hidden or (up is not None and nodes[up].get('broken', False))


def likeness(a, b):
    """How far two piece names are apart, where the letter for near / middle / far (l, m, s) hardly counts."""
    free = lambda c: c in 'lmsLMS_'
    row = [0.0]
    for c in b:
        row.append(row[-1] + (0.1 if free(c) else 1.0))
    for x in a:
        old, row = row, [row[0] + (0.1 if free(x) else 1.0)]
        for j, y in enumerate(b):
            swap = 0.0 if x == y else 0.1 if x in 'lmsLMS' and y in 'lmsLMS' else 1.0
            row.append(min(old[j] + swap, old[j + 1] + (0.1 if free(x) else 1.0), row[j] + (0.1 if free(y) else 1.0)))
    return row[-1]


def broken_like(far, near):
    """Middle and far models have no break links of their own, only the same pieces under almost the same names (a3_l, a3_m,
    a3_s; pot_af, potM_af). Their broken pieces are hidden like those of the near model (the game draws none of them: saved
    frame of stage 04). Returns the names of the pieces hidden."""
    top = lambda nodes: [i for i, nd in enumerate(nodes) if nd['parent'] == 0]
    known = [(near[i]['name'].split('|')[-1], bool(near[i].get('broken'))) for i in top(near)]
    if any(nd.get('broken') for nd in far) or not any(b for _, b in known):
        return []
    hidden = set()
    for i in top(far):
        name = far[i]['name'].split('|')[-1]
        near_by = min(known, key=lambda k: likeness(name, k[0]))
        if near_by[1] and likeness(name, near_by[0]) < 2.0:
            hidden.add(i)
    for i, nd in enumerate(far):
        if nd['parent'] in hidden:
            hidden.add(i)
        nd['broken'] = i in hidden
    return [far[i]['name'].split('|')[-1] for i in sorted(hidden) if far[i]['parent'] == 0]


def tree(d, sub):
    entries, count = struct.unpack('>HH', d[4:8])
    mat_at = struct.unpack('>I', d[12:16])[0]
    at = attributes(sub)
    lm = counted(at.get('OpbbLighMapData', b''))
    cols = {k: per_node(v, count) for k, v in at.items() if k != 'OpbbLighMapData' and v and len(v) % (4 * count) == 0}
    nodes, stack = [], []
    for i in range(count):
        nm, ml, nmesh, depth, _, flags, mi = struct.unpack('>IIBBBBI', d[entries + 16 * i:entries + 16 * i + 16])
        m = struct.unpack('>16f', d[mat_at + 64 * mi:mat_at + 64 * mi + 64])
        meshes = []
        for k in range(nmesh):
            x, kind = struct.unpack('>II', d[ml + 8 * k:ml + 8 * k + 8])
            meshes.append((cstr(d, x), kind))
        del stack[depth:]
        nodes.append({'name': cstr(d, nm), 'parent': stack[-1] if stack else None, 'matrix': m, 'meshes': meshes,
                      'lightmap': lm[i][0] if i < len(lm) and lm[i] else 0,
                      'attr': {k: v[i] for k, v in cols.items()}})
        stack.append(i)
    # the number a placed-object model is called by (stored as "|model:OpLocatorObjectIndex")
    for k, v in at.items():
        if k.endswith(':OpLocatorObjectIndex') and nodes:
            nodes[0]['object_index'] = struct.unpack('>I', v[:4])[0]
    # the distances of one placed object are stored under its own name ("|group|object:LODModelInfo"): near up to, middle up to,
    # 1 = gone beyond, that distance
    by_name = {}
    for nd in nodes:
        by_name.setdefault(nd['name'], []).append(nd)
    for k, v in at.items():
        if k.endswith(':LODModelInfo') and len(v) >= 16:
            for nd in by_name.get(k[:-len(':LODModelInfo')], []):
                nd['attr']['LODModelInfo'] = struct.unpack('>4I', v[:16])
    raw = at.get('OpMapBreakObject')
    if raw and nodes:
        mark_broken(nodes, break_links(raw, count))
    return nodes
