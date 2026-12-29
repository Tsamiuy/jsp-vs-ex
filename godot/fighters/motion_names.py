"""python motion_names.py [NNN ...]: motion number -> file name, as the game counts them -> OUT/motion_names/NNN.json
{"0": {"0": name, ..} base form, "1".."3": other forms, "s1".."s9": that skill pack when the character is a Support};
empty places are left out"""
import json, os, re, sys
import jsarc, settings
char = jsarc.Cpk('character')


def names(num):
    out = {}
    def add(who, last, b):
        l = out.setdefault(who, [])
        l.append(last.rsplit('.', 1)[0] if b else None)
    if num < '200':
        for n, b in char.files('character/battle_character/battle_character_%s_m.pak' % num):
            g = re.match(num + r'(?:_([123]))?_character_animation_san', n.split('/')[0])
            if g:
                add(g[1] or '0', n.split('/')[-1], b)
    for m in range(1, 21):
        k = 'character/battle_character_assist_skill/%s/battle_character_assist_skill_%s_%02d_m.pak' % (num, num, m)
        if not char.toc.get(k, (0, 0))[1]:
            continue
        for n, b in char.files(k):
            g = re.match(r'battle_assist_anime_%s_%02d_(\d\d)_(..)' % (num, m), n)
            if g and g[2] == 'sa':
                add('s%d' % m + ('.%d' % int(g[1]) if int(g[1]) else ''), n.split('/')[-1], b)
    return {w: {'count': len(l), 'names': {str(i): x for i, x in enumerate(l) if x}} for w, l in out.items()}


if __name__ == '__main__':
    out = os.path.join(settings.OUT, 'motion_names')
    os.makedirs(out, exist_ok=True)
    todo = sys.argv[1:] or settings.FIGHTER_NUMBERS + settings.SUPPORT_NUMBERS
    for num in todo:
        try:
            r = names(num)
        except KeyError as e:
            print(num, 'not there', e)
            continue
        json.dump(r, open(os.path.join(out, num + '.json'), 'w'), indent=0)
        print(num, {w: (v['count'], len(v['names'])) for w, v in r.items()})
