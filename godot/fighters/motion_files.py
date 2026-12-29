"""Which motion files belong to a character and what they are called in the .glb; animations() lists what a .glb
holds."""
import glob, json, os, struct


def motions_of(folder):
    """(animation name, path): battle motions by their own name, Support / skill packs as sNN_<name>, then the face
    motions."""
    found = []
    for pack in sorted(glob.glob(os.path.join(glob.escape(folder), "motions", "*"))):
        tag = os.path.basename(pack)
        prefix = "" if tag.startswith("battle_character_") and "assist" not in tag else "s" + tag[-2:] + "_"
        for p in sorted(glob.glob(os.path.join(glob.escape(pack), "*.san"))):
            stem = os.path.splitext(os.path.basename(p))[0]
            stem = stem.split("_", 1)[1] if stem[:3].isdigit() else stem   # without the character's number in front
            found.append((prefix + stem, p))
    for p in sorted(glob.glob(os.path.join(glob.escape(folder), "*_facial_*.san"))):
        found.append(("facial_" + p.rsplit("_facial_", 1)[1][:-4], p))
    return found


def animations(path):
    with open(path, 'rb') as f:
        h = f.read(20)
        return [a['name'] for a in json.loads(f.read(struct.unpack('<I', h[12:16])[0])).get('animations', [])]
