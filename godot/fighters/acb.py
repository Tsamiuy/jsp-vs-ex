"""CRI ACB / AWB sound banks: @UTF tables, cue names, and the AFS2 archive of waves inside (or beside) them."""
import struct


def utf(b):
    """One @UTF table -> list of row dicts. Data columns come back as bytes."""
    assert b[:4] == b'@UTF', b[:8]
    size = struct.unpack('>I', b[4:8])[0]
    t = b[8:8 + size]
    _, rows_at, str_at, data_at, _, ncol, rowlen, nrow = struct.unpack('>HHIIIHHI', t[:24])
    s = lambda o: t[str_at + o:t.index(b'\0', str_at + o)].decode('utf-8', 'replace')
    F = {0: '>B', 1: '>b', 2: '>H', 3: '>h', 4: '>I', 5: '>i', 6: '>Q', 7: '>q', 8: '>f', 9: '>d'}

    def value(p, ty):
        if ty == 10:
            return s(struct.unpack('>I', t[p:p + 4])[0]), p + 4
        if ty == 11:
            o, n = struct.unpack('>II', t[p:p + 8])
            return t[data_at + o:data_at + o + n], p + 8
        n = struct.calcsize(F[ty])
        return struct.unpack(F[ty], t[p:p + n])[0], p + n

    cols, p = [], 24
    for _ in range(ncol):
        fl = t[p]
        name = s(struct.unpack('>I', t[p + 1:p + 5])[0])
        p += 5
        const = None
        if fl & 0x20:
            const, p = value(p, fl & 15)
        cols.append((name, fl, const))
    out = []
    for r in range(nrow):
        p = rows_at + r * rowlen
        row = {}
        for name, fl, const in cols:
            if fl & 0x40:
                row[name], p = value(p, fl & 15)
            else:
                row[name] = const
        out.append(row)
    return out


def afs2(b):
    """AFS2 archive -> {wave id: bytes}."""
    assert b[:4] == b'AFS2', b[:8]
    osz, idsz = b[5], struct.unpack('<H', b[6:8])[0]
    n, align = struct.unpack('<IH', b[8:14])
    ids = [int.from_bytes(b[16 + i * idsz:16 + (i + 1) * idsz], 'little') for i in range(n)]
    q = 16 + n * idsz
    off = [int.from_bytes(b[q + i * osz:q + (i + 1) * osz], 'little') for i in range(n + 1)]
    up = lambda x: (x + align - 1) // align * align
    return {ids[i]: b[up(off[i]):off[i + 1]] for i in range(n)}


def table(head, name):
    d = head.get(name) or b''
    return utf(d) if d[:4] == b'@UTF' else []
