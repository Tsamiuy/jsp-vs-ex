"""python names_for_godot.py [NNN ...]: live/names/NNN.json for live_play.gd: a list of motion packs of that character,
{count, support, names {number: name in the .glb}, lengths {number: game units}}"""
import glob, json, os, struct, sys
import settings
sys.path.insert(0, settings.SPINDLE)
from spindle.formats.jstars import srd
X = settings.OUT; H = settings.LIVE + '/names'
def order(m):
    """bone names in the game's own order (the $SKL block)"""
    b = '%s/%s/%s_01p_PS3' % (settings.DATA, m[:3], m); rd = lambda e: open(b + e, 'rb').read() if os.path.isfile(b + e) else b''
    return [x['name'].split('|')[-1] for x in srd.Model(rd('.srd'), rd('.srdi'), rd('.srdv')).bones]
os.makedirs(H, exist_ok=True)
for c in (sys.argv[1:] or sorted(f[:3] for f in os.listdir(X + '/motion_names'))):
  for second in (False, True):      # NNN_1.json = the second form's own model (Goku and 16 others)
    N = json.load(open(X + '/motion_names/%s.json' % c)); f = ([g for g in sorted(glob.glob(settings.MODELS + '/%s_*.glb' % c)) if g[:-4].endswith('_1') == second] or [None])[0]
    if not f:
        if not second: print(c, 'no model')
        continue
    b = open(f, 'rb').read(); j = json.loads(b[20:20 + struct.unpack_from('<I', b, 12)[0]])
    L = {a['name']: max(j['accessors'][s['input']]['max'][0] for s in a['samplers']) * 30 for a in j.get('animations', [])}
    def name(w, n): p = 's%02d_' % int(w[1:].split('.')[0]) + n[4:] if w[0] == 's' else ''; return p if p in L else n[4:]
    P = [dict(count=v['count'], support=w[0] == 's', names={k: name(w, n) for k, n in v['names'].items()}, lengths={k: round(L[name(w, n)], 2) for k, n in v['names'].items() if name(w, n) in L}) for w, v in N.items()]
    json.dump(dict(model=os.path.basename(f)[:-4], bones=order(os.path.basename(f)[:-4]), packs=P), open(H + '/%s%s.json' % (c, '_1' if second else ''), 'w')); print(c, [(p['count'], p['support'], len(p['lengths'])) for p in P])
