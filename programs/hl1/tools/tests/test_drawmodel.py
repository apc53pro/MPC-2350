"""How much of a model is left at each distance."""
import struct
import unittest

import numpy as np

from build_hl1 import INSTALL
from hlconv.drawmodel import KEEP, Source, bind_pose, draw_model, read_triangles

MAX_CORNERS = 512               # in src/render/figure.c


def area(corners, faces):
    a, b, c = (corners[faces[:, k]] for k in range(3))
    return float(np.linalg.norm(np.cross(b - a, c - a), axis=1).sum()) / 2


def original(path):
    """(pose, surface of each of its models) in Valve's file."""
    s = Source(path.read_bytes(), path.name)
    count, at = s.get("2i", 140)
    pose = bind_pose([(s.get("i", at + 112 * i + 32)[0], None, s.get("6f", at + 112 * i + 64), None) for i in range(count)])
    parts, part_at = s.get("2i", 204)
    out = []
    for i in range(parts):
        models, _, model_at = s.get("3i", part_at + 76 * i + 64)
        for m in range(models):
            meshes, mesh_at, verts, bone_at, vert_at = s.get("5i", model_at + 112 * m + 72)
            owner = s.bytes(bone_at, verts)
            corners = np.array([pose[b][0] @ np.array(s.get("3f", vert_at + 12 * v)) + pose[b][1] for v, b in enumerate(owner)])
            faces = []
            for k in range(meshes):
                n, tri_at, ref = s.get("3i", mesh_at + 20 * k)
                faces += [[c[0] for c in t] for t, _ in read_triangles(s, tri_at, ref)] if n else []
            out.append(area(corners, np.array(faces)) if faces else 0)
    return pose, out


def drawn(data, pose):
    """[level][model] = (corners, triangles, surface) in the board's file."""
    head = struct.unpack_from("<4s17If3H", data)
    models, meshes, vertices, triangles, scale, levels = head[11], head[12], head[13], head[14], head[18], head[21]
    out = []
    for level in range(levels):
        rows = []
        for m in range(models):
            v, vn, t, tn = struct.unpack_from("<4H", data, meshes + 8 * (level * models + m))
            points = [struct.unpack_from("<3hB", data, vertices + 12 * (v + i)) for i in range(vn)]
            corners = np.array([pose[b][0] @ (np.array(p) * scale) + pose[b][1] for *p, b in points])
            faces = np.array([struct.unpack_from("<3H", data, triangles + 24 * (t + i)) for i in range(tn)])
            rows.append((vn, tn, area(corners, faces) if tn else 0))
        out.append(rows)
    return out


class ShapeTest(unittest.TestCase):
    def keeps_its_shape(self, name):
        path = INSTALL / f"models/{name}.mdl"
        pose, whole = original(path)
        for level, rows in enumerate(drawn(draw_model(path)[0], pose)):
            for (corners, _, left), before in zip(rows, whole):
                self.assertGreaterEqual(left, (KEEP[level] - 0.02) * before, f"{name}, distance {level}")
                self.assertLessEqual(corners, MAX_CORNERS)

    def test_loader(self):
        """The machine beside the tram: 3,423 triangles in many separate pieces."""
        self.keeps_its_shape("loader")

    def test_apache(self):
        self.keeps_its_shape("apache")

    def test_grunt(self):
        self.keeps_its_shape("hgrunt")


if __name__ == "__main__":
    unittest.main()
