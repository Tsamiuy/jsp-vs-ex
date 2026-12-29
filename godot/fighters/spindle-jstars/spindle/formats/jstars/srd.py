"""The .srd model container of J-Stars Victory VS+ (PS3, big-endian): blocks, meshes, materials, textures, skeleton.

A model is three files with one stem: NAME.srd (the description), NAME.srdi (vertex and index data) and NAME.srdv
(texture data). Plain Python; nothing here imports Blender.

A block is a 4-byte tag ("$VTX"), u32 data size, u32 sub-block size, u32, then the data (padded to 16) and the
sub-blocks (the same layout, padded to 16). Every block has a $RSI sub-block: the block's name and the places of its
resources in the .srdi (place bit 0x20000000) or the .srdv (0x40000000).

Read so far: $VTX (vertex streams of plain floats, bone names, weights), the u16 triangle strips, $MSH (mesh ->
material), $MAT (texture slots), $TXI (texture name -> file name), $TXR (size, format, place) and $SKL (bones:
depth-first order with a depth word, a local 4x3 matrix and the inverse of the world matrix).
"""
import struct

IN_SRDI, IN_SRDV, PLACE = 0x20000000, 0x40000000, 0x1FFFFFFF
FORMATS = {0x0F: "DXT1", 0x11: "DXT5", 0x13: "DXT5"}   # 0x13: the normal maps, DXT5-sized (channel use not checked)
SLOT_ROLES = {"COLORMAP0": "base_color"}   # the other slots are recorded as "other"


class SrdError(ValueError):
    pass


def blocks(data, start=0, end=None):
    """Yield (tag, data, sub-blocks) for the blocks in data[start:end]."""
    end = len(data) if end is None else end
    p = start
    while p + 16 <= end and data[p:p + 1] == b"$":
        tag = data[p:p + 4].decode("latin1")
        size, sub_size, _ = struct.unpack(">III", data[p + 4:p + 16])
        q = (p + 16 + size + 15) & ~15
        yield tag, data[p + 16:p + 16 + size], data[q:q + sub_size]
        p = (q + sub_size + 15) & ~15


def cstring(data, offset):
    end = data.find(b"\0", offset)
    return data[offset:len(data) if end < 0 else end].decode("latin1")


def resource_info(sub):
    """The $RSI of a block: (resources [(place, size)], name)."""
    for tag, d, _ in blocks(sub):
        if tag == "$RSI":
            count = d[3] if d[3] != 0xFF else 0
            name_at = struct.unpack(">I", d[12:16])[0]
            resources = [struct.unpack(">II", d[16 + 16 * i:24 + 16 * i]) for i in range(count)]
            return resources, cstring(d, name_at)
    return [], ""


def strips_to_triangles(indices):
    """u16 triangle strips, 0xFFFF starting a new strip; degenerate triangles dropped."""
    out, run = [], []
    for v in list(indices) + [0xFFFF]:
        if v != 0xFFFF:
            run.append(v)
            continue
        for i in range(len(run) - 2):
            a, b, c = (run[i], run[i + 1], run[i + 2]) if i % 2 == 0 else (run[i + 1], run[i], run[i + 2])
            if a != b and b != c and a != c:
                out.append((a, b, c))
        run = []
    return out


class Model:
    def __init__(self, srd, srdi, srdv):
        self.srd, self.srdi, self.srdv = srd, srdi, srdv
        if srd[:4] != b"$CFH":
            raise SrdError("not an .srd file (no $CFH block at the start)")
        self.vertices, self.meshes, self.materials = {}, [], {}
        self.texture_files, self.textures, self.bones = {}, {}, []
        for tag, d, sub in blocks(srd):
            resources, name = resource_info(sub)
            if tag == "$VTX":
                self.vertices[name] = self._vtx(d, resources, name)
            elif tag == "$MSH":
                words = struct.unpack(">I2H", d[:8])
                self.meshes.append({"path": name, "vertices": cstring(d, words[1]), "material": cstring(d, words[2])})
            elif tag == "$MAT":
                count = d[0x16]
                pairs = [struct.unpack(">HH", d[0x18 + 4 * i:0x1C + 4 * i]) for i in range(count)]
                self.materials[name] = {"slots": [(cstring(d, slot), cstring(d, tex)) for tex, slot in pairs],
                                        "floats": struct.unpack(">3f", d[4:16])}
            elif tag == "$TXI":
                self.texture_files[name] = cstring(d, 20)
            elif tag == "$TXR":
                _, swizzle, width, height, _, fmt, mips = struct.unpack(">IHHHHBB", d[:14])
                self.textures[name] = {"width": width, "height": height, "format": fmt, "mips": mips,
                                       "place": resources[0][0], "size": resources[0][1]}
            elif tag == "$SKL":
                self.bones = self._skl(d)

    def _buffer(self, place, size):
        src = self.srdv if place & IN_SRDV else self.srdi
        at = place & PLACE
        if at + size > len(src):
            raise SrdError("a resource lies outside its data file (the .srdi / .srdv does not belong to this .srd)")
        return src, at

    def _vtx(self, d, resources, name):
        _, attr_at, mesh_type, count, _, _, streams, _, streams_at, floats_at, bones_at = \
            struct.unpack(">IHHIHBBHHHH", d[:24])
        stream = [struct.unpack(">IB", d[streams_at + 8 * i:streams_at + 8 * i + 5]) for i in range(streams)]
        attrs = {}
        for p in range(attr_at, streams_at - 7, 8):
            _, offset, s, usage, layer, _, _ = struct.unpack(">HBBBBBB", d[p:p + 8])
            attrs[usage, layer] = (s, offset)   # parts with wrinkles, eyes or hair have two sets of texture coordinates
        bone_names = []
        for p in range(bones_at, floats_at - 1, 2):
            at = struct.unpack(">H", d[p:p + 2])[0]
            if at:
                bone_names.append(cstring(d, at))
        if len(resources) < 2:
            raise SrdError(f"mesh {name}: no vertex and index resources")
        src, at = self._buffer(*resources[0])

        def read(usage, fmt, size, layer=0):
            if (usage, layer) not in attrs or attrs[usage, layer][0] >= len(stream):
                return None
            s, offset = attrs[usage, layer]
            base, stride = stream[s]
            return [struct.unpack(fmt, src[at + base + i * stride + offset:at + base + i * stride + offset + size])
                    for i in range(count)]

        isrc, iat = self._buffer(*resources[1])
        n = resources[1][1] // 2
        faces = strips_to_triangles(struct.unpack(f">{n}H", isrc[iat:iat + 2 * n]))
        if faces and max(max(f) for f in faces) >= count:
            raise SrdError(f"mesh {name}: an index points past the vertices")
        return {"positions": read(1, ">3f", 12), "normals": read(2, ">3f", 12), "uvs": read(4, ">2f", 8),
                "uvs2": read(4, ">2f", 8, 1), "weights": read(7, ">4f", 16), "joints": read(8, ">4I", 16),
                "bone_names": bone_names, "faces": faces, "type": mesh_type}

    @staticmethod
    def _skl(d):
        records_at, count = struct.unpack(">HH", d[4:8])
        bones, trail = [], []   # trail[depth] = the last bone seen at that depth
        for i in range(count):
            r = d[records_at + i * 0x80:records_at + (i + 1) * 0x80]
            name_at, _, depth, flag, _ = struct.unpack(">HHHBB", r[:8])
            f = struct.unpack(">24f", r[8:104])
            # Local matrix: three basis rows and a translation row (row vectors). As column-vector rows:
            local = [[f[0], f[3], f[6], f[9]], [f[1], f[4], f[7], f[10]], [f[2], f[5], f[8], f[11]], [0, 0, 0, 1]]
            parent = trail[depth - 1] if depth > 0 and depth - 1 < len(trail) else None
            world = local if parent is None else matmul(bones[parent]["world"], local)
            del trail[depth:]
            trail.append(i)
            bones.append({"name": cstring(d, name_at), "parent": parent, "world": world, "flag": flag,
                          "inverse_world_translation": f[21:24]})
        return bones

    def dds(self, name):
        """One texture as the bytes of a .dds file (the game's block-compressed data with a DDS header)."""
        t = self.textures[name]
        if t["format"] in RAW_FORMATS:
            return self._dds_raw(t)
        fourcc = FORMATS.get(t["format"])
        if fourcc is None:
            raise SrdError(f"texture {name}: format {t['format']:#x} is not known")
        src, at = self._buffer(t["place"], t["size"])
        mips = max(t["mips"], 1)
        block = 8 if fourcc == "DXT1" else 16
        linear = max(1, (t["width"] + 3) // 4) * max(1, (t["height"] + 3) // 4) * block
        flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x80000 | (0x20000 if mips > 1 else 0)
        caps = 0x1000 | (0x400000 | 0x8 if mips > 1 else 0)
        header = struct.pack("<4s7I44x", b"DDS ", 124, flags, t["height"], t["width"], linear, 0, mips)
        header += struct.pack("<2I4s5I", 32, 0x4, fourcc.encode(), 0, 0, 0, 0, 0)
        header += struct.pack("<5I", caps, 0, 0, 0, 0)
        return header + src[at:at + t["size"]]


# 0x01: A8R8G8B8 (stage skies); 0x04: 16-bit, read as A1R5G5B5 (stage plants).
RAW_FORMATS = (0x01, 0x04)


def _argb1555(v):
    a = 255 if v & 0x8000 else 0
    r, g, b = (v >> 10) & 31, (v >> 5) & 31, v & 31
    return bytes(((b << 3) | (b >> 2), (g << 3) | (g >> 2), (r << 3) | (r >> 2), a))


def _in_rows(data, width, height, mips, size):
    """Uncompressed pixels as the console keeps them, put into plain rows: a pixel's place takes the bits of x and y
    in turns, and what is left of the longer side's bits follows."""
    out, at = [], 0
    for n in range(mips):
        w, h = max(1, width >> n), max(1, height >> n)
        across, down, bit = [0] * w, [0] * h, 0
        for b in range(max(w, h).bit_length() - 1):
            for places, side in ((across, w), (down, h)):
                if side >> (b + 1):
                    for i in range(side):
                        places[i] |= (i >> b & 1) << bit
                    bit += 1
        for y in down:
            for x in across:
                p = at + (x | y) * size
                out.append(data[p:p + size])
        at += w * h * size
    return b"".join(out)


def _model_dds_raw(self, t):
    """An uncompressed texture as a 32-bit BGRA .dds (all mips)."""
    src, at = self._buffer(t["place"], t["size"])
    mips = max(t["mips"], 1)
    data = _in_rows(src[at:at + t["size"]], t["width"], t["height"], mips, 4 if t["format"] == 0x01 else 2)
    if t["format"] == 0x01:
        out = bytearray(len(data))
        out[0::4], out[1::4], out[2::4], out[3::4] = data[3::4], data[2::4], data[1::4], data[0::4]
    else:
        out = bytearray()
        for i in range(0, len(data) - 1, 2):
            out += _argb1555(struct.unpack(">H", data[i:i + 2])[0])
    flags = 0x1 | 0x2 | 0x4 | 0x8 | 0x1000 | (0x20000 if mips > 1 else 0)
    caps = 0x1000 | (0x400000 | 0x8 if mips > 1 else 0)
    header = struct.pack("<4s7I44x", b"DDS ", 124, flags, t["height"], t["width"], t["width"] * 4, 0, mips)
    header += struct.pack("<2I4s5I", 32, 0x41, b"\0\0\0\0", 32, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000)
    header += struct.pack("<5I", caps, 0, 0, 0, 0)
    return header + bytes(out)


Model._dds_raw = _model_dds_raw


def matmul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]
