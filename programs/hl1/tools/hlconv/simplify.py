"""Mesh simplification by merging a corner into a neighbor. Never makes new corners, so bones and texture places stay valid."""
import heapq

import numpy as np

EDGE_WEIGHT, BONE_WEIGHT, SEAM_WEIGHT = 8.0, 0.3, 0.5


def _plane(a, b, c):
    n = np.cross(b - a, c - a)
    size = float(np.sqrt(n @ n))
    return (n / size, size / 2) if size > 1e-9 else (None, 0.0)


def _quadric(normal, point, weight):
    p = np.append(normal, -normal @ point)
    return np.outer(p, p) * weight


def simplify(points, bones, faces, target, keep=0.0):
    """faces: ((v, s, t), (v, s, t), (v, s, t), material). Returns the faces left: about `target` of them, or more
    where fewer would lose more of the surface than the part to keep."""
    points = np.asarray(points, float)

    def surface(some):
        return sum(_plane(*(points[c[0]] for c in f[:3]))[1] for f in some)
    faces = {i: list(f) for i, f in enumerate(faces) if len({c[0] for c in f[:3]}) == 3}
    around = {}
    for i, f in faces.items():
        for c in f[:3]:
            around.setdefault(c[0], set()).add(i)
    q = {v: np.zeros((4, 4)) for v in around}
    edges = {}
    for i, f in faces.items():
        a, b, c = (points[x[0]] for x in f[:3])
        n, area = _plane(a, b, c)
        if n is None:
            continue
        for x in f[:3]:
            q[x[0]] += _quadric(n, a, area)
        for k in range(3):
            u, v = f[k][0], f[(k + 1) % 3][0]
            edges.setdefault((min(u, v), max(u, v)), []).append((i, n))
    for (u, v), users in edges.items():             # an open edge must not shrink
        if len(users) == 1:
            along = points[v] - points[u]
            side = np.cross(along, users[0][1])
            size = float(np.sqrt(side @ side))
            if size > 1e-9:
                wall = _quadric(side / size, points[u], EDGE_WEIGHT * float(along @ along))
                q[u] += wall
                q[v] += wall
    version = dict.fromkeys(around, 0)
    left = surface(faces.values())
    floor, full = left * keep, False

    def moves(u, v, loose):
        """The faces around u with u merged into v, or None if that would damage the mesh."""
        shared = around[u] & around[v]
        if not shared:
            return None
        place = {}
        for i in shared:
            corner = {c[0]: c for c in faces[i][:3]}
            place[(corner[u][1:], faces[i][3])] = corner[v]
        out, stretched = {}, 0
        for i in around[u] - shared:
            f = faces[i]
            at = next(k for k in range(3) if f[k][0] == u)
            to = place.get((f[at][1:], f[3]))
            if to is None:
                if not loose:
                    return None
                same = [c for j in around[v] if faces[j][3] == f[3] for c in faces[j][:3] if c[0] == v]
                if not same:
                    return None
                to = min(same, key=lambda c: (c[1] - f[at][1]) ** 2 + (c[2] - f[at][2]) ** 2)
                stretched += 1
            new = list(f)
            new[at] = to
            if len({c[0] for c in new[:3]}) < 3:
                return None
            before, _ = _plane(*(points[c[0]] for c in f[:3]))
            after, area = _plane(*(points[c[0]] for c in new[:3]))
            if after is None or before is not None and before @ after < 0.25:
                return None
            out[i] = new
        return shared, out, stretched

    def cost(u, v, stretched=0):
        p = np.append(points[v], 1)
        d = points[u] - points[v]
        length = float(d @ d)
        return float(p @ (q[u] + q[v]) @ p) + length * length * (
            1e-4 + BONE_WEIGHT * (bones[u] != bones[v]) + SEAM_WEIGHT * (stretched > 0)) * 0.05

    for loose in (False, True):
        heap = []

        def offer(u, v):
            m = moves(u, v, loose)
            if m:
                heapq.heappush(heap, (cost(u, v, m[2]), u, v, version[u], version[v]))
        pairs = {(a[0], b[0]) for f in faces.values() for a in f[:3] for b in f[:3] if a[0] != b[0]}
        if len(faces) <= target or full:
            break
        for u, v in sorted(pairs):
            offer(u, v)
        while heap and len(faces) > target:
            _, u, v, vu, vv = heapq.heappop(heap)
            if u not in version or v not in version or version[u] != vu or version[v] != vv:
                continue
            m = moves(u, v, loose)
            if not m:
                continue
            gone, changed, _ = m
            left += surface(changed.values()) - surface(faces[i] for i in {*gone, *changed})
            if left < floor:
                full = True
                break
            for i in gone:
                for c in faces.pop(i)[:3]:
                    around[c[0]].discard(i)
            for i, f in changed.items():
                faces[i] = f
                around[v].add(i)
            q[v] = q[v] + q[u]
            del around[u], version[u]
            near = {c[0] for i in around[v] for c in faces[i][:3]} | {v}
            for n in near:
                version[n] += 1
            again = {(a[0], b[0]) for n in near for i in around[n] for a in faces[i][:3] for b in faces[i][:3]
                     if a[0] != b[0] and (a[0] in near or b[0] in near)}
            for a, b in sorted(again):
                offer(a, b)
    return [tuple(f) for f in faces.values()]
