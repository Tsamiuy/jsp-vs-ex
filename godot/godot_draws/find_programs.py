"""Copies the shader programs named in programs.txt out of your own installed game, so that the first start can
prepare them.
    python find_programs.py GAME_ARCHIVES EBOOT.elf SHADER_FOLDER [programs.txt]
GAME_ARCHIVES  the folder with partition_op_character_ps3.cpk and the same for map, battle and progress (only read)
SHADER_FOLDER  the folder RSX_RD_CACHE names; ucode_v1.bin is written there. Keep it on your PC: it holds parts of
               the game.
Run it again when programs.txt or the archives have changed; when nothing changed it ends at once. programs.txt itself
holds no part of the game, only hashes, places and numbers.
It needs the folder "fighters" of this kit beside this one."""
import hashlib, multiprocessing, os, struct, sys, types
HERE = os.path.dirname(os.path.abspath(__file__))
# FNV-1a with the toolkit's own start value
PRIME, ALL = 1099511628211, (1 << 64) - 1
SEED = 1469598103934665603


def reader(folder):
    """The archive reader of the fighters part of this kit, for the archives in this folder."""
    sys.modules['settings'] = types.SimpleNamespace(GAME=folder)
    sys.path.insert(0, os.path.join(HERE, '..', 'fighters'))
    import jsarc
    return jsarc


def fnv(b, h=SEED):
    for x in b:
        h = ((h ^ x) * PRIME) & ALL
    return h


def vertex_hash(b):
    """b: the program as it lies in the file."""
    return fnv(turned(b))


def turned(b):
    """Every word the other way round: the PS3 is big-endian, the renderer holds vertex programs little-endian."""
    out = bytearray(len(b))
    for i in range(4):
        out[i::4] = b[3 - i::4]
    return bytes(out)


def pixel_hash(b):
    """The program without the constants that lie between its instructions; 0 when it has no end. As
    rsx_fp_structural_hash."""
    # an instruction is 16 bytes, its half words swapped; a source of kind 2 is a constant in the next 16 bytes
    h, p, steps, consts = fnv(struct.pack('<I', 0x31535046)), 0, 0, 0
    while p + 16 <= len(b):
        h = fnv(b[p:p + 16], h)
        steps += 1
        w = [struct.unpack('>H', b[p + k + 2:p + k + 4])[0] << 16 | struct.unpack('>H', b[p + k:p + k + 2])[0]
                for k in (0, 4, 8, 12)]
        p += 16
        if any(x & 3 == 2 for x in w[1:]):
            if p + 16 > len(b):
                return 0
            consts += 1
            p += 16
        if w[0] & 1:
            return fnv(struct.pack('<I', consts), fnv(struct.pack('<I', steps), h))
    return 0


def read_list(path):
    """({file number: (archive, name)}, [(hash, kind, size, file number, place)])"""
    files, programs = {}, []
    for line in open(path, encoding='ascii'):
        t = line.split()
        if line[:2] == 'F ':
            files[int(t[1])] = (t[2], t[3] if len(t) > 3 else '')
        elif line[:2] == 'U ':
            programs.append((int(t[1], 16), t[2], int(t[3]), int(t[4]), int(t[5])))
    return files, programs


def start_worker(game, eboot):
    global JSARC, EBOOT, ARCHIVES
    JSARC, EBOOT, ARCHIVES = reader(game), eboot, {}


def take(job):
    """One file of the game: (its programs as ucode_v1.bin holds them, how many are not where the list says)."""
    part, name, programs = job
    if part == 'EBOOT':
        b = open(EBOOT, 'rb').read()
    else:
        if part not in ARCHIVES:
            ARCHIVES[part] = JSARC.Cpk(part)
        if name not in ARCHIVES[part].toc:
            return [], len(programs)
        b = ARCHIVES[part].get(name)
    found = []
    for h, kind, size, _, at in programs:
        u = b[at:at + size]
        if (vertex_hash(u) if kind == 'v' else pixel_hash(u)) == h:
            found.append(struct.pack('<QI', h, len(u)) + (turned(u) if kind == 'v' else u))
    return found, len(programs) - len(found)


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    game, eboot, out = sys.argv[1:4]
    names = sys.argv[4] if len(sys.argv) > 4 else os.path.join(HERE, 'programs.txt')
    # mark: from which list, archives and EBOOT it was made
    to, mark = os.path.join(out, 'ucode_v1.bin'), os.path.join(out, 'ucode_v1.txt')
    now = hashlib.sha256(open(names, 'rb').read()).hexdigest() + ''.join(' %d'
            % os.path.getsize(os.path.join(game, f)) for f in sorted(os.listdir(game))
            if f.endswith('.cpk')) + ' %d' % os.path.getsize(eboot)
    if os.path.isfile(to) and os.path.isfile(mark) and open(mark).read() == now:
        return
    path = os.path.join(HERE, '..', 'fighters', 'jsarc.py')
    if not os.path.isfile(path):
        sys.exit('Missing fighters/jsarc.py. Keep fighters beside godot_draws or start with --no-shader-list.')
    reader(game)   # check the import before starting any workers
    files, programs = read_list(names)
    print('taking the shader programs out of the installed game, only this once')
    result, wrong = [], 0
    jobs = [files[n] + ([p for p in programs if p[3] == n],) for n in sorted(files)]
    # unpacking is nearly all of the work: half of the processor's threads share it, 8 at most
    # the processor threads this program may use; Python before 3.13 only knows those of the PC
    processors = getattr(os, 'process_cpu_count', os.cpu_count)() or 2
    with multiprocessing.Pool(max(1, min(8, processors // 2)), start_worker, (game, eboot)) as pool:
        for k, (found, missing) in enumerate(pool.imap(take, jobs)):
            print('\rshader programs: file %d of %d ' % (k + 1, len(jobs)), end='', flush=True)
            result += found
            wrong += missing
    os.makedirs(out, exist_ok=True)
    with open(to + '.part', 'wb') as f:
        f.write(b''.join(result))
    os.replace(to + '.part', to)
    with open(mark, 'w') as f:
        f.write(now)
    print('\n%d programs copied, %d not found where the list says%s'
            % (len(result), wrong, '; those are made while you play' if wrong else ''))


if __name__ == '__main__':
    main()
