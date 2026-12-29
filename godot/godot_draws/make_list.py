"""Writes programs.txt from what the game noted while somebody played it (programs_v1.bin in the shader folder).
    python make_list.py GAME_ARCHIVES EBOOT.elf OUT.txt programs_v1.bin [more programs_v1.bin ...]
An OUT.txt that exists is added to. The list holds no part of the game: hashes of its shader programs, where each one
lies in the game's files, and the numbers of the render state they were used with."""
import os, struct, sys
import find_programs as fp
# the kinds of record in programs_v1.bin (rd_warm.h)
PROG, VAR, REC = 0x31505244, 0x31565244, 0x31525244
# sizes of WarmProg, rsx_be_render_state, rsx_vertex_layout_plan, WarmVar. They must match the build that wrote the
# file, and the one that reads the list: both compare them.
WARM, STATE, LAYOUT, VARIANT = 208, 140, 44, 112
RECIPE = 376   # rsx_program_recipe
LIST = RECIPE + STATE + LAYOUT + 8   # ListProg in rd_live.h
# the shader blocks in the game's files, and the files that have them
KINDS = (b'$PSD', 'p'), (b'$VSD', 'v')
SOURCES = (('character', 'character/model/character_model_', '_m.pak'), ('map', 'map/battle_map/map', '_m.pak'),
        ('battle', 'battle/', '_m.pak'), ('progress', 'progress/worldmap/', '_m.pak'))


def words(b):
    """a struct as text: place:value for each word that is not 0, in hex"""
    return ' '.join('%x:%x' % (i, w) for i, w in enumerate(struct.unpack('<%dI' % (len(b) // 4), b)) if w)


def unwords(s, size):
    b = bytearray(size)
    for t in s.split():
        i, w = t.split(':')
        struct.pack_into('<I', b, int(i, 16) * 4, int(w, 16))
    return bytes(b)


def noted(path, have):
    """adds one programs_v1.bin to have: {numbers of a program: [variants]}"""
    b = open(path, 'rb').read()
    if struct.unpack('<4I', b[:16]) != (2 | RECIPE << 8, WARM, VARIANT, STATE):
        sys.exit(path + ' is from another version')
    progs, recipes, variants, at = {}, {}, {}, 16
    while at + 16 <= len(b):
        kind, n = struct.unpack('<II', b[at:at + 8])
        r = b[at + 16:at + 16 + n]
        at += 16 + n
        key = r[:8]
        if len(r) < n:
            break
        if kind == PROG:
            progs[key] = r[8:WARM]
        elif kind == REC:
            recipes.setdefault(key, []).append(r[8:])
        elif kind == VAR:
            variants.setdefault(key, []).append(r[8:])
    lost = 0
    for key, p in progs.items():
        if key not in recipes:
            lost += 1
            continue
        state = bytearray(p[:STATE])
        # the alpha reference is a constant of the draw, not of the program
        state[8:12] = bytes(4)
        for r in recipes[key]:
            v = have.setdefault(r + bytes(state) + p[STATE:STATE + LAYOUT + 8], [])
            v += [x for x in variants.get(key, []) if x not in v]
    return len(progs), lost


def programs(b):
    """every shader program in an unpacked file: (kind, place, bytes)"""
    for tag, kind in KINDS:
        p = b.find(tag)
        while p >= 0:
            size, sub = struct.unpack('>II', b[p + 4:p + 12]) if p + 12 <= len(b) else (0, 0)
            q = (size + 15 & ~15) + 16 + p
            if b[q:q + 4] == b'$RSI' and sub:
                d = q + 16
                n = b[d + 3] if b[d + 3] != 255 else 0
                for i in range(n):
                    place, length = struct.unpack('>II', b[d + 16 + 16 * i:d + 24 + 16 * i])
                    if not place & 0x60000000 and 0 < length <= 65536:
                        yield kind, d + place, b[d + place:d + place + length]
            p = b.find(tag, p + 1)


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    game, eboot, out = sys.argv[1:4]
    have = {}
    if os.path.isfile(out):
        last = None
        if open(out, encoding='ascii').readline().split() != ['v1', str(LIST), str(VARIANT)]:
            sys.exit(out + ' is from another version: move it away first')
        for line in open(out, encoding='ascii'):
            if line[:2] == 'P ':
                last = have.setdefault(unwords(line[2:], LIST), [])
            elif line[:2] == 'V ':
                v = unwords(line[2:], VARIANT)
                if v not in last:
                    last.append(v)
        print('%d programs in the old list' % len(have))
    for f in sys.argv[4:]:
        n = len(have)
        print('%s: %d programs, %d without numbers, %d new' % ((f,) + noted(f, have) + (len(have) - n,)))
    need = {}
    for p in have:
        vp, fph, fixed, vn, fn = struct.unpack('<QQ3I', p[:28])
        if not fixed:
            need[vp] = max(vn, need.get(vp, 0))
            need[fph] = max(fn, need.get(fph, 0))
    jsarc, found, size, hashes = fp.reader(game), {}, {}, {}   # found: {file: {hash: (kind, place, size)}}
    def look(name, b):
        size[name] = len(b)
        f = found[name] = {}
        for kind, at, u in programs(b):
            if (kind, u) not in hashes:
                h = hashes[kind, u] = fp.vertex_hash(u) if kind == 'v' else fp.pixel_hash(u)
            h = hashes[kind, u]
            if h in need and h not in f and len(u) >= need[h]:
                f[h] = (kind, at, len(u))
    look(('EBOOT', ''), open(eboot, 'rb').read())
    for part, start, end in SOURCES:
        cpk = jsarc.Cpk(part)
        for name in sorted(cpk.toc):
            if name.startswith(start) and name.endswith(end) and '_param_' not in name:
                look((part, name), cpk.get(name))
    use, left = [('EBOOT', '')], set(need) - set(found['EBOOT', ''])
    while left:   # few and small files that hold all of them
        best = max(found, key=lambda n: len(left & set(found[n])) / (size[n] + 50000))
        if not left & set(found[best]):
            break
        use.append(best)
        left -= set(found[best])
    with open(out + '.part', 'w', encoding='ascii', newline='\n') as o:
        o.write(
                'v1 %d %d\n# Shader programs the game uses: where each one lies in the game\'s own files and the numbers it is made with. No part of the game.\n'
                % (LIST, VARIANT))
        o.write(
                '# F file, archive, name   U hash, kind, size, file, place   P words of a program   V words of a pipeline made from it\n')
        done = set()
        for i, n in enumerate(use):
            o.write(('F %d %s %s' % ((i,) + n)).rstrip() + '\n')
            for h, (kind, at, length) in sorted(found[n].items(), key=lambda x: x[1][1]):
                if h not in done:
                    done.add(h)
                    o.write('U %016x %s %d %d %d\n' % (h, kind, length, i, at))
        for p in sorted(have):
            o.write('P %s\n' % words(p))
            for v in sorted(have[p]):
                o.write('V %s\n' % words(v))
    os.replace(out + '.part', out)
    print('%d programs with %d pipelines, made from %d shader programs in %d files; %d shader programs not found'
            % (len(have), sum(map(len, have.values())), len(need), len(use), len(left)))


if __name__ == '__main__':
    main()
