"""On/off keys of model parts and the camera's field of view in a .san motion (not read by san.py). $ANM data: +0x18 u32
table, +0x24 u16 record count; a record is 0x18 bytes: u32 name offset (scene path), u32 kind (0 = a part,
0x01000000 = a camera), u32 key count, u32 times (f32 frames), u32 values (f32; part: 0 = hidden, 1 = shown; camera:
radians), f32 the value when there are no keys.
read(file) -> {scene path: (kind, [(frame, value)], value without keys)}"""
import struct


def read(b):
    n = struct.unpack('>I', b[0x14:0x18])[0]
    d = b[0x20:0x20 + n]
    at, count = struct.unpack('>I', d[0x18:0x1C])[0], struct.unpack('>H', d[0x24:0x26])[0]
    out = {}
    for i in range(count):
        nm, kind, k, t, v, last = struct.unpack('>5If', d[at + 0x18 * i:at + 0x18 * i + 0x18])
        assert t + 4 * k <= n and v + 4 * k <= n and nm < n
        name = d[nm:d.index(b'\0', nm)].decode('latin1')
        out[name] = (kind,
                list(zip(struct.unpack('>%df' % k, d[t:t + 4 * k]), struct.unpack('>%df' % k, d[v:v + 4 * k]))), last)
    return out
