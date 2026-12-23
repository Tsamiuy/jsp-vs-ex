"""The archive reader, the converters and the settings are shared with the fighters part of this kit: found here."""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
SHARED = os.environ.get('JSTARS_KIT_FIGHTERS') or os.path.join(HERE, '..', 'fighters')
if not os.path.isfile(os.path.join(SHARED, 'stage_to_godot.py')): sys.exit('the fighters part of this kit is missing (expected in %s)' % SHARED)
SHARED = os.path.abspath(SHARED); sys.path.insert(0, SHARED)
import jsarc, settings
STAGES = ['%02d' % i for i in range(12)]
PACKED = os.path.join(settings.DATA, 'stages')
