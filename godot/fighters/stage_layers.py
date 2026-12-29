# Surfaces of a stage that lie on each other in one plane. The files have a few of them, such as a road laid on the
# ground of the distance with 0.01 mm between the two. Which one is seen then changes with every movement of the camera.
#
# lift(meshes, materials, geometry) moves the smaller shape 2 mm towards the side it is seen from. Only fixed, solid
# shapes that face the same way and share at least 1 m2; shapes with several places, moving or breaking parts stay as
# they are.
# Shapes that lie on each other belong together, and only groups that share 20 m2 or more in all are touched: single
# walls and frames that meet in a small spot keep the place the game gives them.
import math
from array import array

GAP, LIFT, CELL, MOST, SHARED, GROUP = 0.0005, 0.002, 2.0, 10000, 1.0, 20.0


def shared_area(a, b):
    """the area two flat triangles have in common"""
    def left(t):
        turn = (t[1][0] - t[0][0]) * (t[2][1] - t[0][1]) - (t[1][1] - t[0][1]) * (t[2][0] - t[0][0])
        return list(t) if turn > 0 else list(t)[::-1]
    p, b = left(a), left(b)
    for i in range(3):
        s, e, q = b[i], b[(i + 1) % 3], []
        side = [(e[0] - s[0]) * (v[1] - s[1]) - (e[1] - s[1]) * (v[0] - s[0]) for v in p]
        for j in range(len(p)):
            k = (j + 1) % len(p)
            if side[j] >= 0:
                q.append(p[j])
            if (side[j] > 0) != (side[k] > 0) and side[j] != side[k]:
                t = side[j] / (side[j] - side[k])
                q.append((p[j][0] + t * (p[k][0] - p[j][0]), p[j][1] + t * (p[k][1] - p[j][1])))
        p = q
        if len(p) < 3:
            return 0.0
    return abs(sum(p[i][0] * p[(i + 1) % len(p)][1] - p[(i + 1) % len(p)][0] * p[i][1] for i in range(len(p)))) / 2


def lift(meshes, materials, geometry):
    """geometry: bytearray, changed in place. Returns [(name above, name below, shared m2)]."""
    cells, shapes, seen = {}, [], set()
    for r in meshes:
        m = materials.get(r['material'], {})
        if (m.get('shader') is None or m.get('mask') or r['position'] in seen or 'ref_mode' in r['name'] or
                r.get('caster') == 2 or r.get('reflection') == 2 or
                any(r.get(k) for k in ('blend', 'broken', 'pieces', 'instances', 'matrix', 'chains'))):
            continue
        seen.add(r['position'])
        p = array('f', bytes(geometry[r['position']:r['position'] + 12 * r['count']]))
        index = array('i', bytes(geometry[r['index']:r['index'] + 4 * r['index_count']]))
        size, me = 0.0, len(shapes)
        for t in range(0, len(index) - 2, 3):
            a, b, c = (p[3 * i:3 * i + 3] for i in index[t:t + 3])
            u, v = [b[i] - a[i] for i in range(3)], [c[i] - a[i] for i in range(3)]
            n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
            length = math.sqrt(sum(x * x for x in n))
            if not 1e-3 < length < math.inf:
                continue
            size += length / 2
            ax = max(range(3), key=lambda i: abs(n[i]))
            i, j = [k for k in range(3) if k != ax]
            su, sv = -n[i] / n[ax], -n[j] / n[ax]
            flat = ((a[i], a[j]), (b[i], b[j]), (c[i], c[j]))
            lo = [math.floor(min(q[k] for q in flat) / CELL) for k in (0, 1)]
            hi = [math.floor(max(q[k] for q in flat) / CELL) for k in (0, 1)]
            if (hi[0] - lo[0] + 1) * (hi[1] - lo[1] + 1) > MOST:
                continue
            item = (me, flat, su, sv, a[ax] - su * a[i] - sv * a[j], length / abs(n[ax]), [x / length for x in n])
            for x in range(lo[0], hi[0] + 1):
                for y in range(lo[1], hi[1] + 1):
                    cells.setdefault((ax, n[ax] > 0, x, y), []).append(item)
        shapes.append([r, size])
    pairs, done = {}, set()
    for (ax, _, x, y), items in cells.items():
        mx, my = (x + .5) * CELL, (y + .5) * CELL
        items = sorted(((q[2] * mx + q[3] * my + q[4], q) for q in items), key=lambda q: q[0])
        for i, (h, q) in enumerate(items):
            for g, w in items[i + 1:]:
                if g - h > 3 * GAP:
                    break
                if w[0] == q[0] or abs(w[2] - q[2]) > 1e-3 or abs(w[3] - q[3]) > 1e-3 or (id(q), id(w)) in done:
                    continue
                done.add((id(q), id(w)))
                done.add((id(w), id(q)))
                cx, cy = [sum(v[c] for v in q[1]) / 3 for c in (0, 1)]
                if abs((q[2] - w[2]) * cx + (q[3] - w[3]) * cy + q[4] - w[4]) > GAP:
                    continue
                if sorted(q[1]) == sorted(w[1]):   # the very same corners never change places
                    continue
                area = shared_area(q[1], w[1]) * q[5]
                key = tuple(sorted((q[0], w[0]), key=lambda k: (shapes[k][1], k)))   # the smaller one first
                pair = pairs.setdefault(key, [0.0, [0.0] * 3])
                pair[0] += area
                pair[1] = [pair[1][k] + area * q[6][k] for k in range(3)]
    kept, group, total = [], list(range(len(shapes))), {}
    for (top, below), (area, way) in sorted(pairs.items(), key=lambda q: -shapes[q[0][0]][1]):
        length = math.sqrt(sum(x * x for x in way))
        if area >= SHARED and length >= 0.9 * area:   # else too little, or on several sides at once
            kept.append((top, below, area, way, length))
            old, new = group[top], group[below]
            group = [new if k == old else k for k in group]
    for top, _, area, _, _ in kept:
        total[group[top]] = total.get(group[top], 0.0) + area
    out, height = [], {}
    for top, below, area, way, length in kept:
        if total[group[top]] < GROUP:
            continue
        out.append((shapes[top][0]['name'], shapes[below][0]['name'], round(area, 2)))
        step = height.get(below, (0, None))[0] + LIFT
        if step > height.get(top, (0, None))[0]:
            height[top] = (step, [x / length for x in way])
    for me, (step, way) in height.items():
        r = shapes[me][0]
        p = array('f', bytes(geometry[r['position']:r['position'] + 12 * r['count']]))
        for i in range(len(p)):
            p[i] += step * way[i % 3]
        geometry[r['position']:r['position'] + 12 * r['count']] = p.tobytes()
    return out
