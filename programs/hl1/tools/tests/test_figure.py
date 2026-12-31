"""The poses the ARM build makes, against Valve's formulas applied to the original .mdl files."""
import math
import struct
import unittest

import numpy as np

from build_hl1 import INSTALL, common_models, map_models
from hlconv.drawmodel import turn
from tests.test_game import GameCase

# struct Figure in src/render/figure.h
FIGURE = struct.Struct("<i3f3f3i2f4B3B2B3xI")


class Reference:
    def __init__(self, path):
        d = self.data = path.read_bytes()
        bones, bones_at, controls, controls_at, _, _, self.sequences, self.sequences_at = struct.unpack_from("<8i", d, 140)
        self.bones = [(struct.unpack_from("<i", d, at + 32)[0], struct.unpack_from("<6i", d, at + 40), struct.unpack_from("<6f", d, at + 64),
                       struct.unpack_from("<6f", d, at + 88)) for at in range(bones_at, bones_at + 112 * bones, 112)]
        self.controls = [struct.unpack_from("<2i3f1i", d, controls_at + 24 * i) for i in range(controls)]

    def value(self, at, frame):
        """StudioCalcBone*: one packed value."""
        while True:
            valid, total = self.data[at], self.data[at + 1]
            if frame < total:
                return struct.unpack_from("<h", self.data, at + 2 + 2 * min(frame, valid - 1))[0]
            frame -= total
            at += 2 + 2 * valid

    def pose(self, sequence, frame, ahead, control, blend, origin, angles):
        at = self.sequences_at + 176 * sequence
        fps, flags = struct.unpack_from("<fi", self.data, at + 32)
        frames, = struct.unpack_from("<i", self.data, at + 56)
        motion, motion_bone = struct.unpack_from("<2i", self.data, at + 68)
        blends, anims = struct.unpack_from("<2i", self.data, at + 120)
        assert struct.unpack_from("<i", self.data, at + 156)[0] == 0, "in another file"
        f = 0 if frames <= 1 else frame * (frames - 1) / 256 + ahead * fps
        if frames > 1:
            f = f % (frames - 1) if flags & 1 else min(f, frames - 1.001)
        whole, part = int(f), f - int(f)
        adjust = []
        for bone, kind, start, end, _, index in self.controls:
            v = start if index > 3 else control[index] * 360 / 256 + start if kind & 0x8000 else start + (end - start) * control[index] / 255
            adjust.append(math.radians(v) if kind & 0x38 else v)

        def joints(which):
            out = []
            for i, (_, users, value, scale) in enumerate(self.bones):
                offsets_at = anims + 12 * (which * len(self.bones) + i)
                offsets = struct.unpack_from("<6H", self.data, offsets_at)
                two = []
                for n in (whole, min(whole + 1, frames - 1)):
                    two.append([value[k] + (adjust[users[k]] if users[k] >= 0 else 0) +
                                (self.value(offsets_at + offsets[k], n) * scale[k] if offsets[k] else 0) for k in range(6)])
                a, b = np.array(two)
                out.append((self.between(turn(a[3:]), turn(b[3:]), part), a[:3] + (b[:3] - a[:3]) * part))
            return out
        pose = joints(0)
        if blends > 1:
            pose = [(self.between(r0, r1, blend / 255), p0 + (p1 - p0) * blend / 255) for (r0, p0), (r1, p1) in zip(pose, joints(1))]
        for k in range(3):
            if motion & 1 << k:
                pose[motion_bone][1][k] = 0
        world = []
        root = turn(np.radians([angles[2], -angles[0], angles[1]])), np.array(origin)
        for (parent, *_), (r, p) in zip(self.bones, pose):
            ur, up = world[parent] if parent >= 0 else root
            world.append((ur @ r, ur @ p + up))
        return world

    @staticmethod
    def between(a, b, f):
        """Turns from a towards b around one axis (slerp)."""
        d = a.T @ b
        angle = math.acos(max(-1, min(1, (np.trace(d) - 1) / 2)))
        if angle < 1e-6 or angle > 3.1:
            return a
        axis = np.array([d[2, 1] - d[1, 2], d[0, 2] - d[2, 0], d[1, 0] - d[0, 1]]) / (2 * math.sin(angle))
        k = np.array([[0, -axis[2], axis[1]], [axis[2], 0, -axis[0]], [-axis[1], axis[0], 0]])
        return a @ (np.eye(3) + math.sin(angle * f) * k + (1 - math.cos(angle * f)) * k @ k)


class FigureTest(GameCase):
    def test_poses(self):
        self.check_poses("c1a0d", ("scientist", "barney", "hgrunt", "islave"))

    def test_poses_of_map_models(self):
        """Models that only few maps use come from the map's own pack."""
        for model in ("apache", "gman"):
            self.assertNotIn(model, common_models())
            self.check_poses(next(m for m, names in map_models().items() if model in names), (model,))

    def check_poses(self, map_name, models):
        game = self.start(map_name, frames=4)
        if len(models) > 1:
            self.assertGreater(struct.unpack("<i", game.uc.mem_read(game.address("figure_count"), 4))[0], 0)
        place, out = game.address("game_log"), game.address("figure_bone")
        checked = 0
        for name in models:
            source = Reference(INSTALL / f"models/{name}.mdl")
            game.uc.mem_write(place, f"models/{name}.mdl".encode() + b"\0")
            number, _ = game.call("figure_find", place)
            self.assertGreaterEqual(number, 0, name)
            for sequence in range(0, source.sequences, max(1, source.sequences // 12)):
                if struct.unpack_from("<i", source.data, source.sequences_at + 176 * sequence + 156)[0]:
                    continue
                frame, ahead, control, blend = 37.5 + 11 * sequence % 200, 0.07, (127, 40, 200, 90), 77
                origin, angles = (100, -50, 20), (10, 130, 5)
                game.uc.mem_write(place, FIGURE.pack(number, *origin, *angles, sequence, 0, 0, frame, ahead, *control, blend, 0, 0, 0, 255, 0))
                game.call("figure_pose", place)
                count = len(source.bones)
                got = np.frombuffer(game.uc.mem_read(out, 48 * count), "<f4").reshape(-1, 3, 4)
                for i, (r, p) in enumerate(source.pose(sequence, frame, ahead, control, blend, origin, angles)):
                    with self.subTest(model=name, sequence=sequence, bone=i):
                        self.assertLess(np.abs(got[i, :, 3] - p).max(), 0.35)
                        self.assertLess(np.abs(got[i, :, :3] - r).max(), 0.03)
                checked += 1
        self.assertGreater(checked, 0)


if __name__ == "__main__":
    unittest.main()
