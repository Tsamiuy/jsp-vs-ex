"""J-Stars Victory VS+ (PS3) motions: .san files (an SRD container with one $ANM block).

Read from the player's own files (a fighter's battle_character_NNN_m pack, NNN_character_animation_san_m), 2026-12-21.
All numbers big-endian. Offsets below are from the start of the $ANM block's data (file offset 0x20).

$ANM data
  +0x00 u32   4 (all 61 of Gintoki's motions)
  +0x04 f32   length in frames (stand 90, rush1_in 8)
  +0x08 u32   offset of the bone track table (0x30)
  +0x0C u32   offset of the scene-node track table (0 = none): same 0x28-byte records, named by scene path.
              Fighters: |model|bind_equipment1 and the like (sword, scooter, helmet) with no keys at all, so what
              shows or hides those parts is elsewhere (open). Stages: the pieces of breakables and scattered parts
              (map00_goku.san: 21 pieces of |map00_scatter_goku_|, flying apart with translation and rotation keys)
  +0x10 u32   offset of the camera track table (0 = none): same records, |camera1 in intros, wins and skill
              cut-ins (translation and rotation keys; field of view and target not found yet)
  +0x18 u32   offset just past the tables (an empty string)
  +0x1C u16   bone track count, +0x1E u16 scene-node track count
  +0x20 u16   camera track count (0 or 1), +0x24 u16 / u16 not known (0..4 / 0x2a9...)
Track record (bones, nodes and cameras alike), 0x28 bytes each:
  +0x00 u32 name offset (bone name, matches the $SKL names)
  +0x04 u32 translation key count, +0x08 u32 rotation key count, +0x0C u32 scale key count
  +0x10 u32 translation times, +0x14 rotation times, +0x18 scale times: arrays of f32 frame numbers. Arrays are
        shared between tracks that key the same frames.
  +0x1C u32 translation values: 16 bytes a key, f32 x, y, z, 1.0. Added to the bone's rest translation, in the
        parent's frame (mirrored face bones: error 0.16 against 1.72 for the bone's own frame).
  +0x20 u32 rotation values: 8 bytes a key, a "smallest three" quaternion:
        bits 63-62 zero, bits 61-60 which component was left out (0 x, 1 y, 2 z, 3 w; 3 on 96 % of keys),
        then three 20-bit fields for the other three, each (v / 0xFFFFF * 2 - 1) / sqrt(2). The fields run from the
        lowest bits up in x, y, z, w order (bits 19-0 hold the first kept component, bits 59-40 the last).
        The left-out one is sqrt(1 - the others squared), positive. The rotation is applied ON TOP of the bone's
        rest rotation (local = rest * motion), it does not replace it: of 17 animated bones with a turned rest, all
        17 hold values near "no rotation", none near the rest. That it works in the bone's
        own frame is likely, not certain: Luffy's mirrored mouth bones fit to 0.1 degree, a few of Ace's do not
       . Field order: keys change 3.7 times more smoothly than with the opposite order, and
        only this order brings both arms down from the T-pose.
  +0x24 u32 scale values: 16 bytes a key, f32 x, y, z, 1.0 (rare: 4 keys in dash_out, 9 in wide1_in).
A count of 0 means the channel is not animated: the bone keeps its rest value.
Frame rate: 30 a second (a guess from the game's 30 fps; stand is 90 frames = 3 s).
"""
import math
import struct

ANM_DATA = 0x20


class SanError(ValueError):
    pass


def _cstring(d, at):
    end = d.index(b"\0", at)
    return d[at:end].decode("latin1")


def _quat(q):
    """Unpack one 64-bit rotation key to (x, y, z, w)."""
    left_out = (q >> 60) & 3
    # the three kept components, lowest bits first, in x, y, z, w order (the highest field is the last one)
    rest = [((q >> s) & 0xFFFFF) / 0xFFFFF * 2.0 - 1.0 for s in (0, 20, 40)]
    rest = [v / math.sqrt(2.0) for v in rest]
    big = math.sqrt(max(0.0, 1.0 - sum(v * v for v in rest)))
    rest.insert(left_out, big)
    n = math.sqrt(sum(v * v for v in rest)) or 1.0
    return tuple(v / n for v in rest)


def read(data):
    """Parse one .san file. Returns {"name", "frames", "fps", "tracks": {bone: {"translation": [(frame, (x, y, z))],
    "rotation": [(frame, (x, y, z, w))], "scale": [(frame, (x, y, z))]}}, "nodes": {path: track}, "cameras": {path: track}} (tracks of the same shape;
    a node or camera with no keys has an empty track)."""
    if data[:4] != b"$CFH" or data[0x10:0x14] != b"$ANM":
        raise SanError("not a .san motion ($CFH then $ANM expected)")
    A = ANM_DATA
    size = struct.unpack(">I", data[0x14:0x18])[0]
    u32 = lambda o: struct.unpack(">I", data[A + o:A + o + 4])[0]
    u16 = lambda o: struct.unpack(">H", data[A + o:A + o + 2])[0]
    frames = struct.unpack(">f", data[A + 4:A + 8])[0]
    table, nodes_at, cams_at = u32(0x08), u32(0x0C), u32(0x10)
    count, node_count, cam_count = u16(0x1C), u16(0x1E), u16(0x20)
    if table + count * 0x28 > size:
        raise SanError("track table runs past the block")

    def times(at, n):
        return struct.unpack(f">{n}f", data[A + at:A + at + 4 * n])

    def vec(at, n):
        return [struct.unpack(">3f", data[A + at + 16 * k:A + at + 16 * k + 12]) for k in range(n)]

    def table_tracks(at, n):
        out = {}
        for i in range(n if at else 0):
            name_at, nt, nr, ns, tt, tr, ts, vt, vr, vs = struct.unpack(">10I", data[A + at + i * 0x28:
                                                                                     A + at + (i + 1) * 0x28])
            track = {}
            if nt:
                track["translation"] = list(zip(times(tt, nt), vec(vt, nt)))
            if nr:
                keys = struct.unpack(f">{nr}Q", data[A + vr:A + vr + 8 * nr])
                track["rotation"] = list(zip(times(tr, nr), [_quat(q) for q in keys]))
            if ns:
                track["scale"] = list(zip(times(ts, ns), vec(vs, ns)))
            out[_cstring(data, A + name_at)] = track
        return out

    tracks = {k: v for k, v in table_tracks(table, count).items() if v}
    rsi = data.find(b"$RSI", 0x20 + size)
    clip = _cstring(data, rsi + 0x20) if rsi >= 0 else ""
    return {"name": clip, "frames": frames, "fps": 30, "tracks": tracks,
            "nodes": table_tracks(nodes_at, node_count), "cameras": table_tracks(cams_at, cam_count)}


# --- turning a motion into Spindle animation tracks (pose values in each bone's own rest frame) ---------------

def _inverse_rigid(m):
    r = [[m[j][i] for j in range(3)] for i in range(3)]
    t = [m[i][3] for i in range(3)]
    return [r[i] + [-sum(r[i][k] * t[k] for k in range(3))] for i in range(3)] + [[0, 0, 0, 1]]


def _mul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


def _mat_quat(m):
    """Rotation part of a 4x4 (rows) as (x, y, z, w)."""
    m00, m01, m02 = m[0][:3]
    m10, m11, m12 = m[1][:3]
    m20, m21, m22 = m[2][:3]
    t = m00 + m11 + m22
    if t > 0:
        s = math.sqrt(t + 1) * 2
        return ((m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, s / 4)
    if m00 > m11 and m00 > m22:
        s = math.sqrt(1 + m00 - m11 - m22) * 2
        return (s / 4, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s)
    if m11 > m22:
        s = math.sqrt(1 + m11 - m00 - m22) * 2
        return ((m01 + m10) / s, s / 4, (m12 + m21) / s, (m02 - m20) / s)
    s = math.sqrt(1 + m22 - m00 - m11) * 2
    return ((m02 + m20) / s, (m12 + m21) / s, s / 4, (m10 - m01) / s)


def _qmul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


def _qconj(q):
    return (-q[0], -q[1], -q[2], q[3])


def _qrot(q, v):
    p = _qmul(_qmul(q, (v[0], v[1], v[2], 0.0)), _qconj(q))
    return p[:3]


def rest_locals(bones):
    """bones: Spindle skeleton bones ({"name", "parent", "matrix" = world rest, rows}). Returns per bone index its
    local rest rotation (x, y, z, w) and translation."""
    out = []
    for b in bones:
        m = b["matrix"]
        local = m if b["parent"] is None else _mul(_inverse_rigid(bones[b["parent"]]["matrix"]), m)
        out.append((_mat_quat(local), (local[0][3], local[1][3], local[2][3])))
    return out


def spindle_animation(motion, skeleton_index, bones, name=None, in_place=False):
    """One Spindle animation ({"name", "skeleton", "fps", "tracks"}) for a skeleton built from the same fighter.
    The root bone NULL carries the move's travel (root motion: rush1_hit goes from 1.03 to 2.4 m forward, counted
    from the start of rush1_in); in_place=True leaves that out, so the fighter stays on the spot.
    Bone names repeat in J-Stars skeletons; Spindle names the later ones NAME.index, so a track goes to the first."""
    first = {}
    for i, b in enumerate(bones):
        first.setdefault(b["name"], i)
    rests = rest_locals(bones)
    tracks = []
    for bone, ch in motion["tracks"].items():
        i = first.get(bone)
        if in_place and bone == "NULL":
            ch = {k: v for k, v in ch.items() if k != "translation"}
        if i is None or not ch:
            continue
        rq, rt = rests[i]
        inv = _qconj(rq)
        frames = sorted({f for key in ch.values() for f, _ in key})
        track = {"bone": bones[i]["name"], "frames": frames}
        if "rotation" in ch:
            # the motion's rotation is already an offset on the rest: Blender's pose value. Spindle wants (w, x, y, z)
            track["rotation"] = []
            prev = None
            for p in (_sample_q(ch["rotation"], f) for f in frames):
                if prev is not None and sum(a * b for a, b in zip(p, prev)) < 0:
                    p = tuple(-c for c in p)
                prev = p
                track["rotation"].append([p[3], p[0], p[1], p[2]])
        if "translation" in ch:
            # the motion's translation is an offset on the rest translation, in the parent's frame
            track["location"] = [list(_qrot(inv, _sample_v(ch["translation"], f))) for f in frames]
        if "scale" in ch:
            track["scale"] = [list(_sample_v(ch["scale"], f)) for f in frames]
        tracks.append(track)
    return {"name": name or motion["name"] or "motion", "skeleton": skeleton_index, "fps": motion["fps"],
            "tracks": tracks}


def _span(keys, f):
    if f <= keys[0][0]:
        return 0, 0, 0.0
    for k in range(1, len(keys)):
        if f <= keys[k][0]:
            a, b = keys[k - 1][0], keys[k][0]
            return k - 1, k, (f - a) / (b - a) if b > a else 0.0
    return len(keys) - 1, len(keys) - 1, 0.0


def _sample_v(keys, f):
    i, j, t = _span(keys, f)
    a, b = keys[i][1], keys[j][1]
    return tuple(a[c] + (b[c] - a[c]) * t for c in range(3))


def _sample_q(keys, f):
    i, j, t = _span(keys, f)
    a, b = keys[i][1], keys[j][1]
    if sum(x * y for x, y in zip(a, b)) < 0:
        b = tuple(-c for c in b)
    q = tuple(a[c] + (b[c] - a[c]) * t for c in range(4))
    n = math.sqrt(sum(c * c for c in q)) or 1.0
    return tuple(c / n for c in q)


if __name__ == "__main__":
    import sys
    for path in sys.argv[1:]:
        with open(path, "rb") as f:
            m = read(f.read())
        keys = sum(len(v) for t in m["tracks"].values() for v in t.values())
        nkeys = sum(len(v) for t in m["nodes"].values() for v in t.values())
        print(f"{path}: {m['frames']:g} frames, {len(m['tracks'])} animated bones, {keys} keys; "
              f"{len(m['nodes'])} nodes ({nkeys} keys), cameras {list(m['cameras'])}")
