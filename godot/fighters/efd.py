"""EEDX203 effect files (.efd2r) of J-Stars Victory VS+: file -> layers -> parts -> key tracks.
The numbered tracks: 1 = place, 2 = turn of the direction a picture leaves in, 8 = reach of a light, 9 = colour of a
light, 17 = how far a picture bends from its own direction to the part's."""
import struct

u32 = lambda b, o: struct.unpack('>I', b[o:o + 4])[0]
f32 = lambda b, o: struct.unpack('>f', b[o:o + 4])[0]
vec = lambda b, o: struct.unpack('>4f', b[o:o + 16])
PART, KEY = 0x5F0, 0x60


def layers(b):
    """Walk the layer chain: [(offset, size)]. +0x04 of a layer is its size; 0 = last."""
    assert b[:7] == b'EEDX203'
    p, out = u32(b, 0x0C), []
    while p < len(b):
        n = u32(b, p + 4)
        out.append((p, n or len(b) - p))
        if not n:
            break
        p += n
    return out


COUNTS = 0x44   # 31 key counts at part+0x44; index -> key track, in file order
# (count index, offset with one key each, key size, name). Tracks after one with more keys move down.
TRACKS = ((1, 0x070, 0x60, 'track1'), (2, 0x0D0, 0x60, 'track2'), (3, 0x130, 0x60, 'size'),
        (8, 0x1F0, 0x60, 'track8'), (9, 0x250, 0x60, 'track9'), (12, 0x3E0, 0x60, 'velocity'),
        (13, 0x440, 0x60, 'rotation'), (14, 0x4A0, 0x60, 'scale'), (15, 0x500, 0x60, 'color'),
        (16, 0x560, 0x40, 'texture'), (17, 0x5A0, 0x50, 'track17'))
KEYSIZE = {17: 0x50, 16: 0x40}


def parts(b, at, size):
    """[(offset, size)] of the parts of one layer; checks that they fill the layer exactly."""
    p, out = at + 0x30, []
    for _ in range(u32(b, at + 0x1C)):
        n = PART + sum(KEYSIZE.get(i, KEY) * (max(x, 1) - 1) for i, x in enumerate(b[p + COUNTS:p + COUNTS + 31]))
        out.append((p, n))
        p += n
    if p != at + size:
        raise ValueError('layer at %#x does not add up' % at)
    return out


def at_fixed(b, p, off):
    """Where a field at `off` (as in a part with one key per track) really is in this part."""
    return p + off + sum(ks * (max(b[p + COUNTS + i], 1) - 1) for i, o, ks, _ in TRACKS if o < off)


def tracks(b, p):
    """name -> [key]; key = {mode, time, flag, value, spread}; the texture key's value is (texture, how many
    cells after the first one is picked from, columns, rows, first cell)."""
    out, shift = {}, 0
    for i, o, ks, name in TRACKS:
        keys = []
        for k in range(max(b[p + COUNTS + i], 1)):
            q = p + o + shift + k * ks
            key = {'mode': u32(b, q), 'time': f32(b, q + 4), 'flag': b[q + 8]}
            if name == 'texture':
                key['value'] = (u32(b, q + 0x30),) + tuple(b[q + 0x35:q + 0x38]) + (b[q + 0x34],)
            else:
                key['value'] = vec(b, q + 0x30)
                key['spread'] = vec(b, q + ks - 0x10)
            keys.append(key)
        out[name] = keys
        shift += (len(keys) - 1) * ks
    return out
