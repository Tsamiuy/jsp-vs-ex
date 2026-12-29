"""Read-only access to the archives of your own installed copy of the game: list a .cpk, get one entry, unpack it,
walk STPK packs."""
import os, struct
import settings
BASE = settings.GAME


def unmask(b):
    b = bytearray(b)
    m = 0x655F
    for i in range(len(b)):
        b[i] ^= m & 0xFF
        m = (m * 0x4115) & 0xFFFF
    return bytes(b)


def utf(b):
    if b[:4] != b'@UTF':
        b = unmask(b)
    assert b[:4] == b'@UTF'
    rows_off = struct.unpack('>I', b[8:12])[0] & 0xFFFF
    str_off, data_off = struct.unpack('>II', b[12:20])
    ncols, width, nrows = struct.unpack('>HHI', b[24:32])
    sizes = [1, 1, 2, 2, 4, 4, 8, 8, 4, 8, 4, 8]
    fmt = ['B', 'b', 'H', 'h', 'I', 'i', 'Q', 'q', 'f', 'd', 'I', 'Q']
    def s(o):
        e = b.index(b'\0', 8 + str_off + o)
        return b[8 + str_off + o:e].decode('latin1')
    cols = []
    p = 0x20
    rp = 0
    for _ in range(ncols):
        fl = b[p]
        st, ty = fl >> 4, fl & 15
        nm = s(struct.unpack('>I', b[p + 1:p + 5])[0])
        p += 5
        if st == 3:
            v = struct.unpack('>' + fmt[ty], b[p:p + sizes[ty]])[0]
            p += sizes[ty]
            cols.append((nm, 3, ty, v))
        elif st == 5:
            cols.append((nm, 5, ty, rp))
            rp += sizes[ty]
        else:
            cols.append((nm, st, ty, None))
    out = []
    for r in range(nrows):
        row = {}
        for nm, st, ty, v in cols:
            if st == 3:
                val = v
            elif st == 5:
                q = 8 + rows_off + r * width + v
                val = struct.unpack('>' + fmt[ty], b[q:q + sizes[ty]])[0]
            else:
                val = None
            if ty == 10 and val is not None:
                val = s(val)
            row[nm] = val
        out.append(row)
    return out


def crilayla(d):
    # CRI's compression: header "CRILAYLA", u32 out size, u32 compressed size (LE); data read backwards bit by bit;
    # the last 0x100 bytes after the data are stored plain and go first in the output
    usize, csize = struct.unpack('<II', d[8:16])
    raw = d[16 + csize:16 + csize + 0x100]
    out = bytearray(usize + 0x100)
    out[:0x100] = raw
    src = 16 + csize - 1
    bits = 0
    bitn = 0
    def get(n):
        nonlocal src, bits, bitn
        v = 0
        while n:
            if bitn == 0:
                bits = d[src]
                src -= 1
                bitn = 8
            take = min(n, bitn)
            v = (v << take) | ((bits >> (bitn - take)) & ((1 << take) - 1))
            bitn -= take
            n -= take
        return v
    w = len(out) - 1
    end = 0x100
    while w >= end:
        if get(1):
            off = get(13) + 3
            ln = 3
            levels = [2, 3, 5, 8]
            k = 0
            while True:
                bits_n = levels[min(k, 3)]
                v = get(bits_n)
                ln += v
                if v != (1 << bits_n) - 1:
                    break
                k += 1
            for _ in range(ln):
                out[w] = out[w + off]
                w -= 1
                if w < end:
                    break
        else:
            out[w] = get(8)
            w -= 1
    return bytes(out)


# $CMP: header 0x20 bytes (+0x10 unpacked size), then chunks: tag, u32 unpacked, u32 chunk size with header, u32
# unknown.
# $CL0: LZ tokens. Even t: literal run of t>>1 bytes. Odd t: copy (t>>1)&0x1F bytes from distance ((t>>6)<<8)|next byte.
# $CLH: the same LZ tokens, Huffman coded in an inner $CH0 block.
def lz(d, p, end, out, base):
    while p < end:
        t = d[p]
        p += 1
        if not t & 1:
            n = t >> 1
            out += d[p:p + n]
            p += n
        else:
            n = (t >> 1) & 0x1F
            dist = ((t >> 6) << 8) | d[p]
            p += 1
            if dist == 0 or dist > len(out) - base:
                raise ValueError('bad dist %d at out %x in %x' % (dist, len(out), p))
            for _ in range(n):
                out.append(out[-dist])


def huff(d, p):
    assert d[p:p + 4] == b'$CH0', d[p:p + 4]
    out_n, in_n, cnt = struct.unpack('>III', d[p + 4:p + 16])
    # one symbol, no bits
    if cnt == 1:
        return bytes([d[p + 19]]) * out_n
    tab = {}
    q = p + 16
    for k in range(cnt):
        c = d[q] | (d[q + 1] << 8)
        ln = d[q + 2] >> 3
        sym = d[q + 3]
        tab[(ln, c)] = sym
        q += 4
    res = bytearray()
    end = p + in_n
    acc = 0
    ln = 0
    bitpos = (q) * 8
    lim = end * 8
    while len(res) < out_n:
        if bitpos >= lim:
            raise ValueError('huff ran out at %d of %d' % (len(res), out_n))
        acc = (acc << 1) | ((d[bitpos >> 3] >> (7 - (bitpos & 7))) & 1)
        ln += 1
        bitpos += 1
        s = tab.get((ln, acc))
        if s is not None:
            res.append(s)
            acc = 0
            ln = 0
        elif ln > 24:
            raise ValueError('no code at %d' % len(res))
    return bytes(res)


def decode(d):
    assert d[:4] == b'$CMP'
    total = struct.unpack('>I', d[16:20])[0]
    out = bytearray()
    p = 0x20
    while p + 16 <= len(d) and d[p:p + 1] == b'$':
        tag = d[p:p + 4]
        a, n, x = struct.unpack('>III', d[p + 4:p + 16])
        base = len(out)
        if tag == b'$CL0':
            lz(d, p + 16, p + n, out, base)
        elif tag == b'$CLH':
            h = huff(d, p + 16)
            assert h[:4] == b'$CL0'
            lz(h, 16, len(h), out, base)
        elif tag == b'$CR0':
            out += d[p + 16:p + n]
        elif tag == b'$CH0':
            out += huff(d, p)
        else:
            raise ValueError('tag %r at %x' % (tag, p))
        if len(out) - base != a:
            raise ValueError('chunk at %x gave %x of %x' % (p, len(out) - base, a))
        p += n
    return bytes(out), total


class Cpk:
    def __init__(self, part):
        self.f = open(os.path.join(BASE, 'partition_op_%s_ps3.cpk' % part), 'rb')
        h = utf(self.f.read(0x800)[0x10:])[0]
        toc = h['TocOffset']
        self.f.seek(toc)
        t = self.f.read(16)
        rows = utf(self.f.read(struct.unpack('<Q', t[8:16])[0]))
        base = min(toc, h.get('ContentOffset', toc))
        self.toc = {(e.get('DirName') or '') + '/' + (e.get('FileName') or ''): (base + e['FileOffset'], e['FileSize'])
                    for e in rows}

    def raw(self, name):
        at, n = self.toc[name]
        self.f.seek(at)
        return self.f.read(n)

    def get(self, name):
        d = self.raw(name)
        if d[:4] == b'$CMP':
            d = decode(d)[0]
        elif d[:8] == b'CRILAYLA':
            d = crilayla(d)
        return d

    def files(self, name):
        d = self.get(name)
        return walk(d) if d[:4] == b'STPK' else [(os.path.basename(name), d)]


def walk(b, s=0, pre=''):
    out = []
    for k in range(struct.unpack('>I', b[s + 8:s + 12])[0]):
        p = s + 16 + k * 48
        off, sz = struct.unpack('>II', b[p:p + 8])
        nm = b[p + 16:p + 48].split(b'\0')[0].decode('latin1')
        if sz and b[s + off:s + off + 4] == b'STPK':
            out += walk(b, s + off, pre + nm + '/')
        else:
            out.append((pre + nm, b[s + off:s + off + sz]))
    return out
