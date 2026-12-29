"""Runs in Blender (headless): one .glb per character model with all its motions -> models/NNN_name.glb.
    blender -b --factory-startup --python-exit-code 1 -P build_models.py -- [NNN ...]
Spindle's J-Stars reader builds the model, glb_motions.py adds the motions, mirror_glb.py turns the result round
(the game's X axis points the other way than Godot's) and checks it. One line per model goes to
models/models.jsonl."""
import glob, json, os, sys, tempfile, time, traceback
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import settings   # noqa: E402
sys.path.insert(0, settings.SPINDLE)
from spindle.core import cli, registry, schema   # noqa: E402
import fighter_reader, glb_motions, mirror_glb, motion_files, san   # noqa: E402
FIT = 0.8   # a motion goes on a model when at least 80 % of its animated bones are in the skeleton


def build(num, model):
    if os.path.getsize(model) == 0:
        return {"status": "empty model"}
    folder = os.path.dirname(model)
    stem = os.path.basename(model)[:-len("_01p_PS3.srd")]
    work = os.path.join(settings.OUT, "work")
    scene = fighter_reader.read_fighter(model, {"textures": os.path.join(work, "textures", num)})
    clips, failed, used, other = [], [], set(), 0
    if scene.get("skeletons"):
        bones = scene["skeletons"][0]["bones"]
        names = {b["name"] for b in bones}
        for name, path in motion_files.motions_of(folder):
            try:
                with open(path, "rb") as f:
                    m = san.read(f.read())
                if not m["tracks"]:
                    continue
                # for this character's other model
                if sum(b in names for b in m["tracks"]) / len(m["tracks"]) < FIT:
                    other += 1
                    continue
                while name in used:
                    name += "_b"
                used.add(name)
                clips.append((name, m, not name.startswith("facial_")))
            except Exception as error:
                # one bad motion must not stop the character
                failed.append(f"{name}: {error!r}")
    schema.validate(scene)
    os.makedirs(work, exist_ok=True)
    # Keep both files out of the list of finished models until the check passes.
    with tempfile.TemporaryDirectory(dir=settings.MODELS) as tmp:
        raw = os.path.join(tmp, "raw.glb")
        turned = os.path.join(tmp, stem + ".glb")
        cli.finish(scene, folder, raw, None)
        count = glb_motions.append(raw, bones, clips) if clips else 0
        good, line = mirror_glb.turn(raw, turned)
        if good:
            os.replace(turned, os.path.join(settings.MODELS, stem + ".glb"))
    return {"status": "ok" if good else "the turned model differs", "motions": count, "for the other model": other,
            "failed motions": failed, "check": line}


def main():
    nums = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    nums = nums or sorted(d for d in os.listdir(settings.DATA) if d.isdigit() and len(d) == 3)
    os.makedirs(settings.MODELS, exist_ok=True)
    registry.load_formats()
    bad = []
    for num in nums:
        folder = os.path.join(settings.DATA, num)
        for model in sorted(glob.glob(os.path.join(glob.escape(folder), "*_01p_PS3.srd"))) or [None]:
            t = time.time()
            info = {"num": num, "model": os.path.basename(model) if model else None}
            try:
                info.update(build(num, model) if model else {"status": "no model in the game files"})
            except Exception:
                info.update(status="failed", trace=traceback.format_exc()[-1500:])
            info["seconds"] = round(time.time() - t, 1)
            if model and info["status"] != "ok":
                bad.append(info["model"] + " (" + info["status"] + ")")
            with open(os.path.join(settings.MODELS, "models.jsonl"), "a", encoding="utf-8") as f:
                f.write(json.dumps(info) + "\n")
            print("MODEL", json.dumps(info), flush=True)
    if bad:
        raise RuntimeError("Models not built: " + ", ".join(bad) + ". See " +
                           os.path.join(settings.MODELS, "models.jsonl"))


main()
