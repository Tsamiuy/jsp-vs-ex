"""Unpacks every character's model files and motions from the game's character archive (the archive is only read).
    python unpack.py [NNN ...]        (default: all character models in the archive)
Model: character_model_NNN_m / _i / _v.pak -> data/NNN/ (.srd, .srdi, .srdv, face motions).
Motions: every $CFH + $ANM file of battle_character_NNN_m and of the Support skill packs ->
data/NNN/motions/<pack>/<name>.san.
Models that only appear in Ultimate Attack scenes (14 characters have one): battle/ultimate_blast/ultimate_blast_NNN ->
data/NNN/NNN_NAME_ult_01p_PS3.*
Pack names are cut at 32 characters, so files are told by their content and cut names are completed."""
import os, re, sys
import jsarc, settings
char = jsarc.Cpk('character')
battle = jsarc.Cpk('battle')
ENDINGS = ('_texture.srd', '_texture.srdv', '_shader.srd', '_facial_eye.san', '_facial_mouth.san', '.srd', '.srdi',
        '.srdv')


def is_motion(b):
    return len(b) > 0x20 and b[:4] == b'$CFH' and b[0x10:0x14] == b'$ANM'


def motion_name(base):
    return re.sub(r'\.(s|sa|san)?$', '', base) + '.san'


def whole_name(base, part):
    """the name of a model file with its cut end put back; unchanged when the end is not certain"""
    if len(base) < 30 or '_01p_PS3' not in base:
        return base
    stem = base.split('_01p_PS3', 1)[0] + '_01p_PS3'
    fit = [e for e in ENDINGS if (stem + e)[:len(base)] == base]
    if part == 'v':
        fit = [e for e in fit if e.endswith('v')] or fit
    return stem + fit[0] if len(fit) == 1 else base


def write(folder, name, b):
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, name), 'wb') as f:
        f.write(b)


def scene_model(num, out):
    """The files of the model that takes the fighter's place, or appears beside it, in the Ultimate Attack scene; their
    names are cut, so they are told apart by content."""
    done = 0
    for part in 'miv':
        name = 'battle/ultimate_blast/ultimate_blast_%s_%s.pak' % (num, part)
        if not battle.toc.get(name, (0, 0))[1]:
            continue
        for path, b in battle.files(name):
            m = re.match(r'(%s_\w+?_ult)_000_01P_PS3' % num, os.path.basename(path), re.I)
            if not b or not m or is_motion(b):
                continue
            end = {'i': '.srdi', 'v': '.srdv'}.get(part) or ('_shader.srd' if b'$VSD' in b else '.srd')
            write(out, m[1] + '_01p_PS3' + end, b)
            done += end == '.srd'
    return done


def unpack(num):
    out = os.path.join(settings.DATA, num)
    models = motions = 0
    for part in 'miv':
        name = 'character/model/character_model_%s_%s.pak' % (num, part)
        if name not in char.toc:
            continue
        for path, b in char.files(name):
            if not b:
                continue
            base = whole_name(os.path.basename(path), part)
            if is_motion(b):
                write(out, motion_name(base), b)
            elif re.search(r'\.srd[iv]?$', base):
                write(out, base, b)
                models += base.endswith('_01p_PS3.srd')
            else:
                # colour tables and other small files
                write(os.path.join(out, 'other'), base, b)
    models += scene_model(num, out)
    packs = ['character/battle_character/battle_character_%s_m.pak' % num]
    packs += sorted(n for n in char.toc if re.search(r'battle_character_assist_skill_%s_\d\d_m\.pak$' % num, n))
    seen = set()
    for name in packs:
        if name not in char.toc or not char.toc[name][1]:
            continue
        tag = os.path.basename(name)[:-6]
        for path, b in char.files(name):
            if not is_motion(b):
                continue
            base = motion_name(os.path.basename(path))
            key = (tag, base)
            if key in seen:
                base = base[:-4] + '_%d.san' % len(seen)
            seen.add(key)
            write(os.path.join(out, 'motions', tag), base, b)
            motions += 1
    return models, motions


if __name__ == '__main__':
    numbers = sys.argv[1:] or sorted({m[1] for n in char.toc
            for m in [re.search(r'character/model/character_model_(\d{3})_m\.pak$', n)] if m})
    for num in numbers:
        print(num, '%d models, %d motions' % unpack(num), flush=True)
