"""window_title_art.py <text> <out .inc> [<preview .png>]
A title for one of the port's own Stage Select windows, in the look of the game's titles (heavy slanted letters with
thick stems and thin bars, yellow at the top to orange at the bottom, a dark brown edge), as one 310x40 DXT5 picture.

No game picture and no font is used: the letters are built here from boxes (stems 7 wide, bars 3 thick, cap height 27,
the slant 0.81 per pixel of height) and the colours are fixed numbers. Letters it can draw: L e i s v.
Output: the DXT5 blocks as a C array body. Needs nothing but Python."""
import struct
import sys
import zlib

W, H, SS = 310, 40, 6
CAP, XH, STEM, LOW, BAR, K = 27.0, 17.0, 7.0, 6.3, 3.0, 0.81
X0, BASE, EDGE, GAP = 4.0, 35.0, 2.1, 2.6
TOP, MID, BOT, EDGE_RGB = (255, 255, 36), (255, 200, 0), (255, 134, 0), (99, 40, 16)


def box(x0, y0, x1, y1, r):
    """a box with round corners: is (x, y) in it (y up from the baseline)"""
    def inside(x, y):
        if not (x0 <= x <= x1 and y0 <= y <= y1):
            return False
        dx, dy = max(x0 + r - x, x - (x1 - r), 0.0), max(y0 + r - y, y - (y1 - r), 0.0)
        return dx * dx + dy * dy <= r * r
    return inside


def slab(xa, ya, xb, yb, w):
    """a leg from (xa, ya) down to (xb, yb), w wide along x"""
    def inside(x, y):
        if not yb <= y <= ya:
            return False
        left = xb + (xa - xb) * (y - yb) / (ya - yb)
        return left <= x <= left + w
    return inside


M0, M1 = (XH - BAR) / 2, (XH + BAR) / 2
# a letter: its width and its steps, (1 fill / 0 cut, shape)
LETTERS = {
    'L': (18.5, [(1, box(0, 0, STEM, CAP, 0.6)), (1, box(0, 0, 18.5, 4.2, 0.6))]),
    'i': (LOW, [(1, box(0, 0, LOW, XH, 0.6)), (1, box(0, XH + 3.6, LOW, CAP, 0.6))]),
    'v': (18.0, [(1, slab(0.0, XH, 6.2, 0.0, 6.6)), (1, slab(11.4, XH, 5.2, 0.0, 6.6))]),
    'e': (17.5, [(1, box(0, 0, 17.5, XH, 4.6)), (0, box(LOW, M1, 17.5 - LOW, XH - BAR, 0.8)), (0, box(LOW, BAR, 20.0, M0, 0.8))]),
    's': (17.5, [(1, box(0, M0, 17.5, XH, 4.6)), (1, box(0, 0, 17.5, M1, 4.6)), (0, box(LOW, M1, 20.0, XH - BAR, 0.8)),
                 (0, box(-2.0, BAR, 17.5 - LOW, M0, 0.8))]),
}


def draw(text):
    w, h = W * SS, H * SS
    fill = [bytearray(w) for _ in range(h)]
    ox = X0
    for ch in text:
        width, steps = LETTERS[ch]
        for row in range(h):
            y = BASE - (row + 0.5) / SS
            if not 0.0 <= y <= CAP:
                continue
            lean = ox + K * y
            for col in range(max(0, int((lean - 1) * SS)), min(w, int((lean + width + 1) * SS))):
                x, on = (col + 0.5) / SS - lean, 0
                for value, shape in steps:
                    if shape(x, y):
                        on = value
                if on:
                    fill[row][col] = 1
        ox += width + GAP
    r = int(EDGE * SS)                                        # the edge: the letters made thicker by r on every side
    wide = []
    for line in fill:
        out, last = bytearray(w), -10 ** 9
        for x in range(w):
            if line[x]:
                last = x
            if x - last <= r:
                out[x] = 1
        last = 10 ** 9
        for x in range(w - 1, -1, -1):
            if line[x]:
                last = x
            if last - x <= r:
                out[x] = 1
        wide.append(int.from_bytes(out, 'little'))
    edge = []
    for y in range(h):
        v = 0
        for k in range(max(0, y - r), min(h, y + r + 1)):
            v |= wide[k]
        edge.append(v.to_bytes(w, 'little'))

    def small(rows):
        return [[sum(sum(rows[y * SS + j][x * SS:x * SS + SS]) for j in range(SS)) / (SS * SS) for x in range(W)] for y in range(H)]
    f, e = small(fill), small(edge)
    pic = []
    for y in range(H):
        t = min(1.0, max(0.0, (y + 0.5 - (BASE - CAP)) / CAP))
        a, b, u = (TOP, MID, t * 2) if t < 0.5 else (MID, BOT, t * 2 - 1)
        g = [a[i] + (b[i] - a[i]) * u for i in range(3)]
        pic.append([tuple(int(round(EDGE_RGB[i] + (g[i] - EDGE_RGB[i]) * f[y][x])) for i in range(3)) + (int(round(e[y][x] * 255)),) for x in range(W)])
    return pic


def to565(c):
    return ((c[0] >> 3) << 11) | ((c[1] >> 2) << 5) | (c[2] >> 3)


def from565(v):
    r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
    return ((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def dxt5(pic):
    out = bytearray()
    for by in range(0, H, 4):
        for bx in range(0, W, 4):
            p = [pic[by + i // 4][bx + i % 4] if bx + i % 4 < W else EDGE_RGB + (0,) for i in range(16)]
            a0, a1, bits = max(q[3] for q in p), min(q[3] for q in p), 0
            if a0 != a1:
                pal = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
                for i, q in enumerate(p):
                    bits |= min(range(8), key=lambda j: abs(pal[j] - q[3])) << (3 * i)
            seen = [q[:3] for q in p if q[3]] or [EDGE_RGB]
            light = lambda c: c[0] * 3 + c[1] * 6 + c[2]
            c0, c1 = to565(max(seen, key=light)), to565(min(seen, key=light))
            c0, c1 = max(c0, c1), min(c0, c1)
            e0, e1, idx = from565(c0), from565(c1), 0
            pal = [e0, e1, [(2 * a + b) // 3 for a, b in zip(e0, e1)], [(a + 2 * b) // 3 for a, b in zip(e0, e1)]]
            if c0 != c1:
                for i, q in enumerate(p):
                    c = q[:3] if q[3] else EDGE_RGB
                    idx |= min(range(4), key=lambda j: sum((pal[j][k] - c[k]) ** 2 for k in range(3))) << (2 * i)
            out += bytes([a0, a1]) + bits.to_bytes(6, 'little') + struct.pack('<HHI', c0, c1, idx)
    return bytes(out)


def png(path, pic, zoom=4, back=(58, 58, 60)):
    raw = bytearray()
    for line in pic:
        row = bytearray([0])
        for q in line:
            a = q[3] / 255.0
            row += bytes(int(round(back[i] + (q[i] - back[i]) * a)) for i in range(3)) * zoom
        raw += row * zoom

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', W * zoom, H * zoom, 8, 2, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(bytes(raw))) + chunk(b'IEND', b''))


if __name__ == '__main__':
    picture = draw(sys.argv[1])
    data = dxt5(picture)
    assert len(data) == 12480
    with open(sys.argv[2], 'w', newline='\n') as f:
        f.write(',\n'.join(', '.join('0x%02X' % b for b in data[i:i + 16]) for i in range(0, len(data), 16)) + '\n')
    if len(sys.argv) > 3:
        png(sys.argv[3], picture)
    print(sys.argv[2], len(data), 'bytes')
