"""Fighter / Support model reader: the jstars.model reader's scene builder (unchanged, imported) with
more ways to find the data.
- NAME.srdi may be missing (stage-like models keep vertices in the .srdv).
- NAME.srdv may be missing: Naruto (004) and Goku (007) keep their textures in NAME_texture.srd / .srdv, as stages do.
- A second model NAME_1_01p_PS3 (Naruto's Kurama, Goku's form ...) without its own textures uses the first model's
  texture files (NNN_name_01p_PS3_texture.srd / .srdv, else NNN_name_01p_PS3.srdv).
"""
import os
from spindle.formats import jstars
from spindle.formats.jstars import srd


def _bytes(p):
    if os.path.isfile(p):
        with open(p, "rb") as f:
            return f.read()
    return b""


def read_fighter(path, options):
    stem = os.path.splitext(path)[0]
    srdv = _bytes(stem + ".srdv")
    model = srd.Model(_bytes(path), _bytes(stem + ".srdi"), srdv)
    texmodel = model
    candidates = [stem + "_texture.srd"]
    if "_1_01p_PS3" in stem:
        first = stem.replace("_1_01p_PS3", "_01p_PS3")
        candidates += [first + "_texture.srd", first + ".srd"]
    if not model.textures:
        for c in candidates:
            if os.path.isfile(c):
                cstem = os.path.splitext(c)[0]
                texmodel = srd.Model(_bytes(c), b"", _bytes(cstem + ".srdv"))
                if texmodel.textures:
                    break
    return jstars._scene(path, model, texmodel, options)
