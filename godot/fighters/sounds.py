"""python sounds.py [size] [shared] [NNN ...]: battle sounds and voices of the game -> OUT/sounds/<who>/NAME.wav and
sounds/<who>/cues.json
who = shared (BATTLE.acb) or a character number.  A cue with several files plays one of them by chance.
size = only count.  Silent stand-ins (1 ms) are not written; cues.json lists them."""
import json, os, struct, sys
import jsarc, acb, hca2wav, settings
arg = sys.argv[1:]
SIZE = 'size' in arg
want = [a for a in arg if a != 'size'] or ['shared'] + settings.FIGHTER_NUMBERS + settings.SUPPORT_NUMBERS
os.makedirs(settings.OUT + '/sounds', exist_ok=True)
os.chdir(settings.OUT)


def commands(b):
    p = 0
    while p + 3 <= len(b):
        code, n = struct.unpack('>HB', b[p:p + 3])
        yield code, b[p + 3:p + 3 + n]
        p += 3 + n


def bank(b, who, awb=None, only=None):
    """-> {cue name: {...}}, files written, bytes, problems"""
    h = acb.utf(b)[0]
    inside = acb.afs2(h['AwbFile']) if h['AwbFile'] else {}
    stream = acb.afs2(awb) if awb else {}
    cues, wf, sy, sq, tr, cmd = (acb.table(h, t) for t in ('CueTable', 'WaveformTable', 'SynthTable', 'SequenceTable',
            'TrackTable', 'CommandTable'))
    out, files, size, bad = {}, 0, 0, []
    for cn in acb.table(h, 'CueNameTable'):
        name = cn['CueName']
        cue = cues[cn['CueIndex']]
        if only is not None and name not in only:
            continue
        r = {'id': cue['CueId'], 'ms': cue['Length'], 'files': []}
        seq = sq[cue['ReferenceIndex']]
        for code, d in commands(cmd[seq['CommandIndex']]['Command']):
            if code == 87:
                r['volume'] = struct.unpack('>H', d)[0] / 100
            elif code == 68:
                r['near'] = struct.unpack('>f', d)[0]
            elif code == 69:
                r['far'] = struct.unpack('>f', d)[0]
        if cue['Length'] <= 1:
            r['silent'] = True
            out[name] = r
            continue
        n = seq['NumTracks']
        for t in range(n):
            try:
                ref = [d
                        for c, d in commands(
                        cmd[tr[struct.unpack('>H', seq['TrackIndex'][2 * t:2 * t + 2])[0]]['EventIndex']]['Command'])
                        if c == 2000][0]
                kind, i = struct.unpack('>HH', ref[:4])
                if kind != 2:
                    raise ValueError('event points at %d' % kind)
                w = wf[struct.unpack('>HH', sy[i]['ReferenceItems'][:4])[1]]
                f = name + ('_%d' % (t + 1) if n > 1 else '') + '.wav'
                size += 44 + 2 * w['NumChannels'] * w['NumSamples']
                files += 1
                r['files'].append(f)
                if SIZE:
                    continue
                x = (stream if w['Streaming'] else inside)[w['Id']]
                rate, ch, _, pcm = hca2wav.decode(x)
                loop = hca2wav.loop_samples(x)
                # what follows the loop is never heard
                if loop and loop[1] + 1 == w['NumSamples']:
                    pcm = pcm[:ch * w['NumSamples']]
                if len(pcm) // ch != w['NumSamples']:
                    bad.append('%s: %d samples, table %d, loop %s' % (name, len(pcm) // ch, w['NumSamples'], loop))
                if loop:
                    r['loop'] = loop
                r['rate'] = rate
                r['peak'] = round(max(max(pcm), -min(pcm)) / 32768, 3)
                hca2wav.write_wav('sounds/%s/%s' % (who, f), rate, ch, pcm, loop)
            except Exception as e:
                bad.append('%s %d: %r' % (name, t, e))
        if n > 1:
            r['pick'] = 'one by chance'
        out[name] = r
    return out, files, size, bad


if __name__ == '__main__':
    tot = [0, 0, 0]
    char = jsarc.Cpk('character')
    for who in want:
        if not SIZE:
            os.makedirs('sounds/' + who, exist_ok=True)
        jobs = []
        if who == 'shared':
            jobs = [(n.split('/')[-1], b, None, None) for n, b in jsarc.Cpk('battle').files(
                    'battle/resident/battle_resident_ALL_m.pak') if n.endswith('BATTLE.acb')]
        else:
            try:
                jobs = [(n, b, None, None) for n, b in char.files(
                        'character/battle_character_sound/jp/battle_character_sound_%s_jp_m.pak' % who)
                        if n.endswith('.acb') and b]
            except KeyError:
                pass
        path = 'sounds/%s/cues.json' % who
        allc = json.load(open(path)) if os.path.exists(path) and not SIZE else {}
        line = []
        for n, b, awb, only in jobs:
            c, f, z, bad = bank(b, who, awb, only)
            allc[n[:-4]] = c
            tot[0] += f
            tot[1] += z
            tot[2] += len(bad)
            line.append('%s %d cues %d files %.1f MB' % (n[:-4], len(c), f, z / 1e6))
            [print('   ', x) for x in bad[:5]]
        if not SIZE and jobs:
            json.dump(allc, open(path, 'w'), indent=1)
        print(who, '; '.join(line) or 'nothing', flush=True)
    print('total %d files, %.1f MB, %d problems' % (tot[0], tot[1] / 1e6, tot[2]))
