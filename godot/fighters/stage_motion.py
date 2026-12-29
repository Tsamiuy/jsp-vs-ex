"""The parts of a stage that move by themselves all the time: stage 04's train on its rails with its wheels, its
windmill and the mansion's radars, the turning clouds of stage 03, stage 06's twinkling stars and far fires, stage 10's
scales with their bells and cages.

The motion is the block $ANM in the file that holds the nodes (the stage, its placed objects, their places). Its keys are
those of a motion file (.san), by node name, 60 steps a second, going round. A motion file of the same name beside the
placed objects (only stage 04 has one) counts before the block: it turns the train's wheels in 60 steps, the block has the
same keys but 800 steps.

A node that hangs on moving ones is written as its chain, from the top down: a number = a track of the table "moves" of
scene.json or effects.json, 16 numbers = a fixed matrix. A track has all three kinds of keys; what the file leaves out
stands at the node's own place, turn or size."""
import os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import san, settings   # noqa: E402
sys.path.insert(0, settings.SPINDLE)
from spindle.formats.jstars import srd   # noqa: E402


def tracks(blob, more=b''):
    """{node: (steps of one round, its keys)} of the nodes that have keys"""
    out = {}
    for tag, d, _ in srd.blocks(blob):
        if tag == '$ANM':
            _take(out, b'$CFH' + bytes(12) + b'$ANM' + struct.pack('>I', len(d)) + bytes(8) + d)
    if more:
        _take(out, more)
    return out


def _take(out, data):
    motion = san.read(data)
    for name, keys in motion['nodes'].items():
        if keys and motion['frames'] > 0:
            out[name] = (motion['frames'], keys)


def beside(path):
    """the motion file of a model file's name, b'' without one. The archives cut long names off, so a file can lack its
    ending"""
    path = os.path.splitext(path)[0]
    for name in (path + '.san', path):
        if os.path.isfile(name):
            with open(name, 'rb') as f:
                return f.read()
    return b''


def _turn(m):
    """the turn (x, y, z, w) and the size of a matrix; its three axes are its rows"""
    size = [sum(v * v for v in m[4 * i:4 * i + 3]) ** 0.5 for i in range(3)]
    a = [[v / (s or 1.0) for v in m[4 * i:4 * i + 3]] for i, s in enumerate(size)]
    four = (1 + a[0][0] - a[1][1] - a[2][2], 1 - a[0][0] + a[1][1] - a[2][2], 1 - a[0][0] - a[1][1] + a[2][2],
            1 + a[0][0] + a[1][1] + a[2][2])   # 4 x*x, 4 y*y, 4 z*z, 4 w*w
    k = max(range(4), key=lambda i: four[i])
    q = [a[1][2] - a[2][1], a[2][0] - a[0][2], a[0][1] - a[1][0]]
    s = [a[0][1] + a[1][0], a[1][2] + a[2][1], a[2][0] + a[0][2]]
    q = [[four[0], s[0], s[2], q[0]], [s[0], four[1], s[1], q[1]], [s[2], s[1], four[2], q[2]], q + [four[3]]][k]
    n = sum(v * v for v in q) ** 0.5
    return [v / n for v in q], size


def mirror(q):
    """as in stage_to_godot.py: the game's X points the other way"""
    return [v * (-1 if (i % 4 == 0) != (i // 4 == 0) else 1) for i, v in enumerate(q)]


class Moves:
    """the table "moves" of one file"""

    def __init__(self):
        self.table, self.numbers, self.kept = [], {}, []

    def chain(self, steps):
        """steps: [(matrix, track or None)] from the node up to the top. None when nothing in it moves"""
        if not any(track for _, track in steps):
            return None
        out = []
        for matrix, track in reversed(steps):
            if track is None:
                m = [round(v, 6) for v in mirror(matrix)]
                if m != [1.0 if i % 5 == 0 else 0.0 for i in range(16)]:
                    out.append(m)
                continue
            key = (id(track), tuple(matrix))
            if key not in self.numbers:
                self.numbers[key] = len(self.table)
                self.kept.append(track)   # its id must not come up again for another one
                self.table.append(self._track(matrix, track))
            out.append(self.numbers[key])
        return out

    @staticmethod
    def _track(matrix, track):
        frames, keys = track
        turn, size = _turn(matrix)
        # keys of the turn alone stand for the whole turn and size, as with the rocks (stage_rocks.py)
        still = {'translation': matrix[12:15], 'rotation': turn, 'scale': [1.0] * 3 if 'rotation' in keys else size}
        sign = {'translation': (-1, 1, 1), 'rotation': (1, -1, -1, 1), 'scale': (1, 1, 1)}
        return dict({kind: [[t] + [round(v * s, 6) + 0.0 for v, s in zip(value, sign[kind])]
                            for t, value in keys.get(kind) or [(0.0, still[kind])]] for kind in still}, frames=frames)
