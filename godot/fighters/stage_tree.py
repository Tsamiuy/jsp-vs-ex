# The $TRE blocks of a J-Stars stage or model: nodes (name, depth, matrix), the meshes on them and their named
# attributes.
# Used by stage_to_godot.py, stage_effects.py and parts.py.
import struct


def rsi_data(sub):
    """The data of a block's $RSI part: names and attributes are in there."""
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
    """attribute name -> its bytes"""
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
    """OpMapBreakObject: per node 0, or kind, place of the piece's name in this block, a hash of unknown use, the
    name hashes of the same piece in the middle and in the far model (1 = none), count of next, count of previous,
    then the name hashes of those pieces (what breaking this one sets off, and what sets this one off).
    Per node None or (kind, previous pieces, place of the name, hashes in the middle and far model)."""
    v, out, k = struct.unpack('>%dI' % (len(raw) // 4), raw[:len(raw) // 4 * 4]), [], 0
    for _ in range(n):
        if v[k] == 0:
            out.append(None)
            k += 1
            continue
        nx, pv = v[k + 5], v[k + 6]
        out.append((v[k], set(v[k + 7 + nx:k + 7 + nx + pv]), v[k + 1], v[k + 3:k + 5]))
        k += 7 + nx + pv
    return out


class Pieces:
    """The breakable pieces of a whole stage. number of a piece = the hash of the name stored with it; the running
    game knows it by the same number. That name is not always the node's own, and exporters add endings to mesh
    names, so the number cannot be worked out from those. add() every file of the stage first, then tree() marks its
    nodes."""

    def __init__(self):
        self.kinds, self.causes, self.far = {}, {}, {}

    def add(self, blocks):
        for tag, d, sub in blocks:
            raw = attributes(sub).get('OpMapBreakObject') if tag == '$TRE' else None
            if raw:
                r = rsi_data(sub)
                for kind, previous, name_at, others in filter(None, break_links(raw, struct.unpack('>H', d[6:8])[0])):
                    number = name_hash(cstr(r, name_at))
                    self.kinds[number], self.causes[number] = kind, previous
                    for h in others:
                        if h != 1:
                            self.far.setdefault(h, []).append(number)

    def hidden(self, number):
        """Is it only there after another one broke? Kinds: 1 = the whole version, gone at the first hit; 2 = the
        remains; 3 = a part that can break itself. A part of kind 3 is hidden at the start only if a piece of kind 1
        brings it (the damaged version of a wall); parts set off by other parts of kind 3 (the eaves and curtains of
        a house) stand there from the start. The piece that brings it can be in another model."""
        kind = self.kinds[number]
        return kind == 2 or kind == 3 and any(self.kinds.get(h) == 1 for h in self.causes[number])

    def mark(self, nodes, raw, sub):
        """nodes[i]['pieces'] = numbers of the pieces the node goes with, nodes[i]['broken'] = hidden at the start.
        Everything under a piece goes with it. Middle and far models have no break links of their own: near models
        name their nodes, and those go when the near piece goes. The game looks the name up in the whole stage and
        hides the node of the model, so every place that uses the model loses the part, and two near models can name
        the same node."""
        links = break_links(raw, len(nodes)) if raw else [None] * len(nodes)
        r = rsi_data(sub)
        for nd, ln in zip(nodes, links):
            up = nodes[nd['parent']] if nd['parent'] is not None else {}
            own = [name_hash(cstr(r, ln[2]))] if ln else self.far.get(name_hash(nd['name'])) or up.get('pieces')
            if own:
                nd['pieces'], nd['broken'] = own, any(map(self.hidden, own)) or up.get('broken', False)


def tree(d, sub, pieces=None):
    """The nodes of one $TRE block, parents first: name, parent (its place in the list), matrix (relative to the parent),
    meshes [name], lightmap (hash of its file name, 0 = none), attr {attribute: words}. With pieces also what
    Pieces.mark() adds."""
    entries, count = struct.unpack('>HH', d[4:8])
    mat_at = struct.unpack('>I', d[12:16])[0]
    at = attributes(sub)
    lm = counted(at.get('OpbbLighMapData', b''))
    cols = {k: per_node(v, count) for k, v in at.items() if k != 'OpbbLighMapData' and v and len(v) % (4 * count) == 0}
    nodes, stack = [], []
    for i in range(count):
        nm, ml, nmesh, depth, _, _, mi = struct.unpack('>IIBBBBI', d[entries + 16 * i:entries + 16 * i + 16])
        m = struct.unpack('>16f', d[mat_at + 64 * mi:mat_at + 64 * mi + 64])
        meshes = []
        for k in range(nmesh):
            meshes.append(cstr(d, struct.unpack('>I', d[ml + 8 * k:ml + 8 * k + 4])[0]))
        del stack[depth:]
        nodes.append({'name': cstr(d, nm), 'parent': stack[-1] if stack else None, 'matrix': m, 'meshes': meshes,
                      'lightmap': lm[i][0] if i < len(lm) and lm[i] else 0,
                      'attr': {k: v[i] for k, v in cols.items()}})
        stack.append(i)
    # the number a placed-object model is called by: the one of its top node ("|model:OpLocatorObjectIndex"). Nodes
    # below can hold one too, left over from the model they were copied from.
    number = at.get(nodes[0]['name'] + ':OpLocatorObjectIndex') if nodes else None
    if number:
        nodes[0]['object_index'] = struct.unpack('>I', number[:4])[0]
    # the distances of one placed object are stored under its own name ("|group|object:LODModelInfo"): near up to,
    # middle up to, 1 = gone beyond, that distance
    by_name = {}
    for nd in nodes:
        by_name.setdefault(nd['name'], []).append(nd)
    for k, v in at.items():
        if k.endswith(':LODModelInfo') and len(v) >= 16:
            for nd in by_name.get(k[:-len(':LODModelInfo')], []):
                nd['attr']['LODModelInfo'] = struct.unpack('>4I', v[:16])
    if pieces and nodes:
        pieces.mark(nodes, at.get('OpMapBreakObject'), sub)
    return nodes
