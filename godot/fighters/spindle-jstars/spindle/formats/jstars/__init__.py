"""J-Stars Victory VS+ (PS3) readers; see srd.py for the format.

jstars.model reads one model: NAME.srd with NAME.srdi and NAME.srdv beside it (the three files of a fighter's
character_model_NNN_m / _i / _v packs, unpacked into one folder). It gives every mesh with its normals, UVs and
skin, the skeleton, and the materials with their colour textures, written as .dds files into the "textures" folder.

jstars.stage reads one battle stage: mapNN.srd, mapNN.srdv and mapNN_texture.srd / .srdv.

Not read here: normal, specular and reflection maps as such (they are recorded on the material only), the shader
parameters, the face parts, motions.
"""
import os

from ...core import files
from ...core.registry import Inputs, Option, Reader
from . import srd


def _companions(path):
    stem = os.path.splitext(path)[0]
    return stem + ".srdi", stem + ".srdv"


def read_model(path, options):
    srdi, srdv = _companions(path)
    for needed in (srdi, srdv):
        if not os.path.isfile(needed):
            raise ValueError(f"{os.path.basename(needed)} is not beside {os.path.basename(path)}")
    with open(path, "rb") as a, open(srdi, "rb") as b, open(srdv, "rb") as c:
        model = srd.Model(a.read(), b.read(), c.read())
    return _scene(path, model, model, options)


def _read(path, companion):
    with open(path, "rb") as f:
        data = f.read()
    extra = b""
    if os.path.isfile(companion):
        with open(companion, "rb") as f:
            extra = f.read()
    return data, extra


def read_stage(path, options):
    """A stage: mapNN.srd with mapNN.srdv (its vertex and index data are in the .srdv; stages have no .srdi), and
    the stage's textures in mapNN_texture.srd / .srdv beside it."""
    stem_path = os.path.splitext(path)[0]
    data, srdv = _read(path, stem_path + ".srdv")
    model = srd.Model(data, b"", srdv)
    tex_path = stem_path + "_texture.srd"
    textures = model
    if os.path.isfile(tex_path):
        tdata, tsrdv = _read(tex_path, stem_path + "_texture.srdv")
        textures = srd.Model(tdata, b"", tsrdv)
    return _scene(path, model, textures, options)


def _scene(path, model, texmodel, options):
    stem = os.path.splitext(os.path.basename(path))[0]
    texture_folder = options.get("textures") or ""

    scene = {"schema": "spindle/scene", "version": 1, "name": stem, "units": {"up": "Y", "scale": 1.0},
             "textures": [], "materials": [], "meshes": [], "skeletons": [], "objects": []}

    # Skeleton. Bone names must be unique for Blender; a repeated name gets its index.
    seen, bone_index = set(), {}
    bones = []
    for i, bone in enumerate(model.bones):
        name = bone["name"] if bone["name"] not in seen else f"{bone['name']}.{i}"
        seen.add(name)
        bone_index.setdefault(bone["name"], i)
        bones.append({"name": name, "parent": bone["parent"], "matrix": bone["world"], "length": 0.03})
    if bones:
        scene["skeletons"].append({"name": stem, "bones": bones})
        scene["objects"].append({"name": stem + "_skeleton", "skeleton": 0})

    # Textures: only those a material uses, each written once as a .dds file.
    texture_index = {}

    def texture(name, colorspace):
        file_name = model.texture_files.get(name) or name
        if file_name not in texmodel.textures:
            file_name = os.path.splitext(file_name)[0]
            if file_name not in texmodel.textures:
                return None
        key = (file_name, colorspace)
        if key not in texture_index:
            out = os.path.join(texture_folder, f"{stem}__{os.path.splitext(file_name)[0]}.dds")
            if texture_folder:
                os.makedirs(texture_folder, exist_ok=True)
                files.write_once(out, texmodel.dds(file_name))
            texture_index[key] = len(scene["textures"])
            scene["textures"].append({"name": file_name, "path": os.path.abspath(out) if texture_folder else out,
                                      "colorspace": colorspace})
        return texture_index[key]

    material_index = {}
    for name, material in model.materials.items():
        spec = {"name": name, "base_color": [1.0, 1.0, 1.0, 1.0], "roughness": 0.7, "metallic": 0.0,
                "textures": [], "properties": {"jstars_floats": " ".join(f"{x:g}" for x in material["floats"])}}
        # The colour map goes first, so previews that show one texture per material show the colour.
        for slot, tex in sorted(material["slots"], key=lambda s: s[0] not in srd.SLOT_ROLES):
            role = srd.SLOT_ROLES.get(slot, "other")
            index = texture(tex, "sRGB" if role == "base_color" else "Non-Color")
            if index is None:
                continue
            spec["textures"].append({"texture": index, "role": role, "uv": 0, "name": slot})
            file_name = scene["textures"][index]["name"]
            if role == "base_color" and texmodel.textures[file_name]["format"] == 0x11:
                spec["alpha_mode"] = "BLEND"
        material_index[name] = len(scene["materials"])
        scene["materials"].append(spec)

    for mesh in model.meshes:
        v = model.vertices.get(mesh["vertices"])
        if v is None or not v["positions"] or not v["faces"]:
            continue
        spec = {"name": mesh["vertices"], "positions": [list(p) for p in v["positions"]],
                "faces": [list(f) for f in v["faces"]], "properties": {"jstars_path": mesh["path"]}}
        if v["normals"]:
            spec["normals"] = [list(n) for n in v["normals"]]
        if v["uvs"]:
            # the file stores v down
            spec["uvs"] = [[[u, 1.0 - t] for u, t in layer] for layer in (v["uvs"], v["uvs2"]) if layer]
        if mesh["material"] in material_index:
            spec["face_materials"] = [material_index[mesh["material"]]] * len(spec["faces"])
        skinned = bool(bones and v["weights"] and v["joints"] and v["bone_names"])
        if skinned:
            local = [bone_index.get(n) for n in v["bone_names"]]
            joints, weights = [], []
            for js, ws in zip(v["joints"], v["weights"]):
                pairs = [(local[j], w) for j, w in zip(js, ws) if w > 0 and j < len(local) and local[j] is not None]
                if not pairs:
                    pairs = [(0, 1.0)]
                joints.append([j for j, _ in pairs])
                weights.append([w for _, w in pairs])
            spec["skin"] = {"skeleton": 0, "joints": joints, "weights": weights}
        scene["objects"].append({"name": mesh["path"].rsplit("|", 1)[-1], "mesh": len(scene["meshes"]),
                                 "armature": 0 if skinned else None,
                                 "properties": {"jstars_path": mesh["path"]}})
        scene["meshes"].append(spec)
    return scene


def model_inputs(path, options):
    return Inputs(os.path.basename(path), (path, *_companions(path)))


def register_readers(registry):
    registry.add(Reader(id="jstars.model", title="jstars", label="J-Stars model (.srd)", extensions=(".srd",),
                        read=read_model, inputs=model_inputs,
                        options={"textures": Option("folder for the model's textures (.dds)", kind="folder")},
                        description="A fighter or other model: NAME.srd with NAME.srdi and NAME.srdv beside it."))
    registry.add(Reader(id="jstars.stage", title="jstars", label="J-Stars stage (mapNN.srd)", extensions=(".srd",),
            read=read_stage, inputs=stage_inputs,
            options={"textures": Option("folder for the stage's textures (.dds)", kind="folder")},
            description="A battle stage: mapNN.srd with mapNN.srdv and mapNN_texture.srd / .srdv beside it."))


def stage_inputs(path, options):
    stem = os.path.splitext(path)[0]
    return Inputs(os.path.basename(path), tuple(p for p in (path, stem + ".srdv", stem + "_texture.srd",
                                                            stem + "_texture.srdv") if os.path.isfile(p)))
