"""Write J-Stars motions straight into a .glb made by the model reader (Blender keys them far too slowly: one fighter
with 217 motions did not finish in 10 minutes). The .glb's bone rests equal the game's (checked per bone below).
glTF node value: translation = rest + motion, rotation = rest * motion, scale = motion. Linear, seconds = frame / 30."""
import json, math, struct
import san


def append(path, bones, clips):
    """clips: [(name, motion, pad)]; pad = also key the rest value of bones other clips move, so clips don't leak."""
    data = open(path, "rb").read()
    n = struct.unpack("<I", data[12:16])[0]
    doc = json.loads(data[20:20 + n])
    blob = bytearray(data[20 + n + 8:])
    rest = san.rest_locals(bones)
    game = {b["name"]: rest[i] for i, b in enumerate(bones)}
    node = {doc["nodes"][k]["name"]: k for s in doc.get("skins", []) for k in s["joints"]}
    for name, k in node.items():
        nd, (rq, rt) = doc["nodes"][k], game[name]
        q, t = nd.get("rotation", [0, 0, 0, 1]), nd.get("translation", [0, 0, 0])
        if 1 - abs(sum(a * b for a, b in zip(q, rq))) > 1e-4 or max(abs(a - b) for a, b in zip(t, rt)) > 1e-3:
            raise ValueError(f"bone {name}: the .glb's rest pose is not the game's")
    cache = {}

    def accessor(rows, kind):
        raw = struct.pack(f"<{len(rows) * len(rows[0])}f", *(x for r in rows for x in r))
        if (raw, kind) in cache:
            return cache[raw, kind]
        doc["bufferViews"].append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(raw)})
        blob.extend(raw)
        acc = {"bufferView": len(doc["bufferViews"]) - 1, "componentType": 5126, "count": len(rows), "type": kind}
        if kind == "SCALAR":
            acc.update(min=list(min(rows)), max=list(max(rows)))
        doc["accessors"].append(acc)
        cache[raw, kind] = len(doc["accessors"]) - 1
        return cache[raw, kind]

    moved = {(b, c) for _, m, pad in clips if pad for b, t in m["tracks"].items() for c in t if b in node}
    animations = []
    for name, m, pad in clips:
        samplers, channels = [], []

        def add(bone, channel, times, values):
            samplers.append({"input": accessor(times, "SCALAR"), "interpolation": "LINEAR",
                             "output": accessor(values, "VEC4" if channel == "rotation" else "VEC3")})
            channels.append({"sampler": len(samplers) - 1, "target": {"node": node[bone], "path": channel}})

        for bone, track in m["tracks"].items():
            if bone not in node:
                continue
            rq, rt = game[bone]
            for channel, keys in track.items():
                if any(b[0] <= a[0] for a, b in zip(keys, keys[1:])):
                    raise ValueError(f"{name}/{bone}: key times do not rise")
                times = [(f / m["fps"],) for f, _ in keys]
                if channel == "translation":
                    values = [tuple(a + b for a, b in zip(rt, v)) for _, v in keys]
                elif channel == "rotation":
                    values, prev = [], None
                    for _, q in keys:
                        q = san._qmul(rq, q)
                        if prev and sum(a * b for a, b in zip(q, prev)) < 0:
                            q = tuple(-c for c in q)
                        values.append(q)
                        prev = q
                else:
                    values = [v for _, v in keys]
                add(bone, channel, times, values)
        if pad:
            for bone, channel in sorted(moved):
                if channel not in m["tracks"].get(bone, {}):
                    rq, rt = game[bone]
                    add(bone, channel, [(0.0,)], [{"translation": rt, "rotation": rq, "scale": (1, 1, 1)}[channel]])
        if channels:
            animations.append({"name": name, "samplers": samplers, "channels": channels})
    if animations:
        doc["animations"] = animations
    while len(blob) % 4:
        blob.append(0)
    doc["buffers"][0]["byteLength"] = len(blob)
    head = json.dumps(doc, separators=(",", ":")).encode()
    head += b" " * (-len(head) % 4)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(head) + len(blob)))
        f.write(struct.pack("<I4s", len(head), b"JSON") + head)
        f.write(struct.pack("<I4s", len(blob), b"BIN\0") + blob)
    return len(animations)
