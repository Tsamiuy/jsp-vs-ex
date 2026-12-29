"""Folders used by all scripts. prepare.py writes them to settings.json beside this file; JSTARS_KIT_SETTINGS names
another file to read instead."""
import json, os, sys
KIT = os.path.dirname(os.path.abspath(__file__))
FILE = os.environ.get('JSTARS_KIT_SETTINGS') or os.path.join(KIT, 'settings.json')
if not os.path.isfile(FILE):
    sys.exit('settings.json is missing: run prepare.py first (see STEPS.txt)')
_s = json.load(open(FILE, encoding='utf-8'))
GAME, INSTALL, BLENDER, OUT = _s['game'], _s['install'], _s['blender'], _s['out']
TOOLS = os.path.join(OUT, 'tools')   # the two shader decompilers
SPINDLE = os.path.join(OUT, 'spindle')   # Spindle with the J-Stars reader added
DATA = os.path.join(OUT, 'data')   # unpacked game files
MODELS = os.path.join(OUT, 'models')   # finished .glb files
FIGHTERS = os.path.join(OUT, 'fighters')   # shaders, textures and part lists
LIVE = os.path.join(OUT, 'live')   # the Godot project
FIGHTER_NUMBERS = ['%03d' % i for i in range(42)]
SUPPORT_NUMBERS = ['%d' % i for i in range(200, 214)]
