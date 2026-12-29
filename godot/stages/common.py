"""The archive reader, the converters and the settings are shared with the fighters part of this kit: found here."""
import os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
# the fighters part, or another folder with the same files
SHARED = os.environ.get('JSTARS_KIT_FIGHTERS') or os.path.join(HERE, '..', 'fighters')
if not os.path.isfile(os.path.join(SHARED, 'stage_to_godot.py')):
    sys.exit('the fighters part of this kit is missing (expected in %s)' % SHARED)
SHARED = os.path.abspath(SHARED)
sys.path.insert(0, SHARED)
import jsarc, settings
STAGES = ['%02d' % i for i in range(12)]
# those with a smaller stage of their own for 2 Players; the one of stage 10 is all but the same
SMALLER = [s for s in STAGES if s != '10']
PACKED = os.path.join(settings.DATA, 'stages')   # where unpack_stage.py puts the files of the stages
