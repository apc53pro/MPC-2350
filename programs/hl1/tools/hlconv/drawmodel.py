"""Models as the board draws them: OUT/<name>.hlm and OUT/<name>.tex. The layout is described in src/render/figure.h.

The .hlm stays in flash: a head with tables, then one block of packed animation per sequence. The .tex is the
texture in two sizes, which goes from the card to graphics memory.
"""
import math
import struct
from concurrent.futures import ProcessPoolExecutor

import numpy as np

from .bsp import FormatError
from .simplify import simplify
from .textures import rgb565

VERSION = 1
LEVELS = (360, 160, 70)         # triangles of a whole character at each level
KEEP = (0.9, 0.78, 0.6)         # of the surface at each level, even if that takes more triangles
ATLAS_W, ATLAS_H, KEY = 256, 128, 0xF81F
CHROME, MASKED = 2, 64
HEADER, BONE, SEQUENCE, PART, MESH, VERTEX, TRIANGLE = 96, 56, 24, 12, 8, 12, 24


class Source:
    """A studio model file, read with bounds checks."""

    def __init__(self, data, where):
        self.data, self.where = data, where

    def get(self, form, at):
        size = struct.calcsize("<" + form)
        if at < 0 or at + size > len(self.data):
            raise FormatError(f"{self.where}: a table lies outside the file")
        return struct.unpack_from("<" + form, self.data, at)

    def bytes(self, at, size):
        if at < 0 or size < 0 or at + size > len(self.data):
            raise FormatError(f"{self.where}: a table lies outside the file")
        return self.data[at:at + size]


def turn(angles):
    """The rotation of a bone from its three angles in radians, as AngleQuaternion makes it."""
    (sr, sp, sy), (cr, cp, cy) = np.sin(angles), np.cos(angles)
    return np.array([[cp * cy, sr * sp * cy - cr * sy, cr * sp * cy + sr * sy],
                     [cp * sy, sr * sp * sy + cr * cy, cr * sp * sy - sr * cy],
                     [-sp, sr * cp, cr * cp]])


def bind_pose(bones):
    """Each bone's (rotation, position) in the model at rest."""
    out = []
    for parent, _, value, _ in bones:
        r, p = turn(np.array(value[3:])), np.array(value[:3])
        if parent >= 0:
            r, p = out[parent][0] @ r, out[parent][0] @ p + out[parent][1]
        out.append((r, p))
    return out


def animation_block(source, at, blends, bones, frames):
    """The packed animation of one sequence: offsets for each bone, then runs of values."""
    end = at + 12 * blends * bones
    source.bytes(at, end - at)
    for i in range(blends * bones):
        start = at + 12 * i
        for offset in source.get("6H", start):
            if not offset:
                continue
            place, left = start + offset, frames
            while left > 0:
                valid, total = source.get("2B", place)
                if not total or not valid:
                    raise FormatError(f"{source.where}: damaged animation")
                place += 2 + 2 * valid
                left -= total
            end = max(end, place)
    return source.bytes(at, end - at) + bytes(-(end - at) % 4)


def read_triangles(source, at, texture):
    """[((vertex, normal, s, t) * 3, texture)] from strips and fans."""
    out = []
    while True:
        count, = source.get("h", at)
        at += 2
        if not count:
            return out
        n = abs(count)
        corners = [source.get("4h", at + 8 * i) for i in range(n)]
        at += 8 * n
        for i in range(n - 2):
            if count < 0:
                t = (corners[0], corners[i + 1], corners[i + 2])
            else:
                t = (corners[i], corners[i + 1], corners[i + 2]) if i % 2 == 0 else (corners[i + 1], corners[i], corners[i + 2])
            out.append((t, texture))


def _shrink(values, width, height, step):
    """Sums over cells of step x step values; the last ones may be smaller."""
    for size, axis in ((height, 0), (width, 1)):
        n = values.shape[axis]
        total = np.concatenate([np.zeros_like(values.take([0], axis)), np.cumsum(values, axis)], axis)
        at = np.minimum(np.arange(size + 1) * step, n)
        low = np.minimum(at.astype(int), n - 1)
        part = (at - low).reshape((-1, 1) if axis == 0 else (1, -1))
        edge = total.take(low, axis) * (1 - part) + total.take(low + 1, axis) * part
        values = np.diff(edge, axis=axis)
    return values


class Atlas:
    """All textures of a model on one sheet. Each one is cut to the part that is used."""

    SIZES = ((32, 32), (64, 32), (64, 64), (128, 64), (128, 128), (ATLAS_W, ATLAS_H))

    def __init__(self, textures, used, sizes=SIZES):
        self.sizes = sizes
        self.places, boxes = {}, {}
        for i, (s0, t0, s1, t1) in used.items():
            _, _, w, h, _ = textures[i]
            s0, t0 = max(0, min(s0, w - 1)), max(0, min(t0, h - 1))
            boxes[i] = (s0, t0, max(s0 + 1, min(s1 + 1, w)), max(t0 + 1, min(t1 + 1, h)))
        for self.shrink in (1, 1.25, 1.5, 1.75, 2, 2.25, 2.5, 2.75, 3, 3.5, 4, 5, 6, 8, 12, 16):
            if self._pack({i: (math.ceil((b[2] - b[0]) / self.shrink), math.ceil((b[3] - b[1]) / self.shrink))
                           for i, b in boxes.items()}):
                break
        else:
            raise FormatError("the textures do not fit")
        sheet = np.zeros((self.height, self.width, 3))
        clear = np.zeros((self.height, self.width), bool)
        self.average = {}
        for i, (x, y, w, h) in self.places.items():
            flags, _, tw, th, (pixels, palette) = textures[i]
            s0, t0, s1, t1 = boxes[i]
            part = pixels.reshape(th, tw)[t0:t1, s0:s1]
            solid = (part != 255 if flags & MASKED else np.ones(part.shape)).astype(float)
            weight = _shrink(solid, w, h, self.shrink)
            whole = _shrink(np.ones(part.shape), w, h, self.shrink)
            part_clear = weight < whole / 2
            part_rgb = np.stack([_shrink(palette[part][..., c] * solid, w, h, self.shrink) for c in range(3)], -1)
            part_rgb /= np.maximum(weight, 1e-6)[..., None]
            if flags & CHROME:                  # a reflection that moves in the game: here the metal's color
                part_rgb[:] = palette[pixels].mean(0)
            # A border of one texel, so that rounding never shows the neighbor.
            sheet[y - 1:y + h + 1, x - 1:x + w + 1] = np.pad(part_rgb, ((1, 1), (1, 1), (0, 0)), "edge")
            clear[y - 1:y + h + 1, x - 1:x + w + 1] = np.pad(part_clear, 1, "edge")
            self.average[i] = part_rgb[~part_clear].mean(0) if not part_clear.all() else np.zeros(3)
        self.boxes, self.sheet, self.clear = boxes, sheet, clear

    def _pack(self, sizes):
        order = sorted(sizes, key=lambda i: (-sizes[i][1], -sizes[i][0], i))
        for self.width, self.height in self.sizes:
            x = y = row = 0
            self.places = {}
            for i in order:
                w, h = sizes[i][0] + 2, sizes[i][1] + 2
                if x + w > self.width:
                    x, y, row = 0, y + row, 0
                if w > self.width or y + h > self.height:
                    break
                self.places[i] = (x + 1, y + 1, w - 2, h - 2)
                x, row = x + w, max(row, h)
            else:
                return True
        return False

    def place(self, i, s, t):
        """Sixteenths of a sheet texel."""
        x, y, w, h = self.places[i]
        s0, t0, _, _ = self.boxes[i]
        u = min(max((s + 0.5 - s0) / self.shrink, 0), w)
        v = min(max((t + 0.5 - t0) / self.shrink, 0), h)
        return round((x + u) * 16), round((y + v) * 16)

    def pixels(self, half):
        rgb, clear = self.sheet, self.clear
        if half:
            rgb = rgb.reshape(self.height // 2, 2, self.width // 2, 2, 3).mean((1, 3))
            clear = clear.reshape(self.height // 2, 2, self.width // 2, 2).mean((1, 3)) >= 0.5
        out = rgb565(np.clip(np.round(rgb), 0, 255).astype(np.uint8))
        out[out == KEY] ^= 0x20
        out[clear] = KEY
        return out.astype("<u2").tobytes()


def _textures(source):
    count, table = source.get("2i", 180)
    out = []
    for i in range(count):
        flags, w, h, at = source.get("4i", table + 80 * i + 64)
        if not (0 < w <= 1024 and 0 < h <= 1024):
            raise FormatError(f"{source.where}: texture of {w}x{h}")
        pixels = np.frombuffer(source.bytes(at, w * h), np.uint8)
        palette = np.frombuffer(source.bytes(at + w * h, 768), np.uint8).reshape(256, 3)
        out.append((flags, i, w, h, (pixels, palette)))
    return out


def _pack16(rgb):
    c = np.clip(np.round(rgb), 0, 255).astype(int)
    return int(c[0] >> 3 << 11 | c[1] >> 2 << 5 | c[2] >> 3)


def draw_model(path, levels=LEVELS):
    """The .hlm and .tex files for a studio model."""
    where = path.name
    source = Source(path.read_bytes(), where)
    if source.bytes(0, 4) != b"IDST" or source.get("i", 4)[0] != 10:
        raise FormatError(f"{where}: not a studio model")
    bone_count, bone_at, control_count, control_at = source.get("4i", 140)
    if not 0 < bone_count <= 128:
        raise FormatError(f"{where}: {bone_count} bones")
    bones = []
    for i in range(bone_count):
        at = bone_at + 112 * i
        parent, _ = source.get("2i", at + 32)
        if not -1 <= parent < i:
            raise FormatError(f"{where}: bone {i} comes before its parent")
        bones.append((parent, source.get("6i", at + 40), source.get("6f", at + 64), source.get("6f", at + 88)))
    pose = bind_pose(bones)

    pictures = source
    if source.get("i", 180)[0] == 0:
        pictures = Source(path.with_name(path.stem + "T.mdl").read_bytes(), path.stem + "T.mdl")
    textures = _textures(pictures)
    refs, families, skin_at = pictures.get("3i", 192)
    skins = [pictures.get(f"{refs}h", skin_at + 2 * refs * f) for f in range(max(1, min(families, 8)))]

    # Meshes, with every corner's texture place.
    parts, models, used = [], [], {}
    part_count, part_at = source.get("2i", 204)
    for i in range(part_count):
        count, base, model_at = source.get("3i", part_at + 76 * i + 64)
        parts.append((base, count, len(models)))
        for m in range(count):
            at = model_at + 112 * m
            meshes, mesh_at, verts, vert_bone, vert_at, normals, _, normal_at = source.get("8i", at + 72)
            triangles = []
            for k in range(meshes):
                n, tri_at, ref = source.get("3i", mesh_at + 20 * k)
                if n:
                    if not 0 <= ref < refs:
                        raise FormatError(f"{where}: a mesh has texture {ref}")
                    triangles += read_triangles(source, tri_at, ref)
            for corners, ref in triangles:
                for skin in skins:
                    flags = textures[skin[ref]][0]
                    for _, _, s, t in corners:
                        if flags & CHROME:
                            s = t = 0
                        box = used.setdefault(skin[ref], [s, t, s, t])
                        box[0], box[1], box[2], box[3] = min(box[0], s), min(box[1], t), max(box[2], s), max(box[3], t)
            owner = list(source.bytes(vert_bone, verts))
            if any(b >= bone_count for b in owner):
                raise FormatError(f"{where}: a corner has no bone")
            local = np.array([source.get("3f", vert_at + 12 * v) for v in range(verts)]).reshape(-1, 3)
            normal = np.array([source.get("3f", normal_at + 12 * v) for v in range(normals)]).reshape(-1, 3)
            models.append((triangles, owner, local, normal))
    if not used:
        raise FormatError(f"{where}: nothing to draw")
    whole = sum(max((len(models[first + m][0]) for m in range(count)), default=0) for _, count, first in parts)
    # Things lying about are small on screen, unlike characters and what the player holds.
    atlas = Atlas(textures, {i: tuple(b) for i, b in used.items()}, Atlas.SIZES[:4] if whole <= 200 else Atlas.SIZES)
    reach = max((float(np.abs(m[2]).max()) for m in models if len(m[2])), default=1.0)
    scale = max(reach / 32767, 1 / 1024)
    mesh_rows, vertex_rows, triangle_rows = [], [], []
    for target, keep in zip(levels, KEEP):
        for triangles, owner, local, normal in models:
            world = [pose[b][0] @ p + pose[b][1] for b, p in zip(owner, local)]
            faces = [((*[(c[0], c[2], c[3]) for c in t],) + (ref,)) for t, ref in triangles]
            sums = {}
            for t, _ in triangles:
                for c in t:
                    sums[c[0]] = sums.get(c[0], 0) + normal[c[1]]
            goal = max(4, round(len(faces) * target / whole)) if whole > target else len(faces)
            faces = simplify(world, owner, faces, goal, keep) if len(faces) > goal else faces
            numbers = {}
            first_vertex, first_triangle = len(vertex_rows), len(triangle_rows)
            for *corners, ref in faces:
                texture = skins[0][ref]
                flat = _pack16(atlas.average[texture])
                places = [atlas.place(texture, *(c[1:] if not textures[texture][0] & CHROME else (0, 0))) for c in corners]
                index = [numbers.setdefault(c[0], len(numbers)) for c in corners]
                triangle_rows.append(struct.pack("<3HBB6HHH", *index, ref, bool(textures[texture][0] & MASKED),
                                                 *(v for p in places for v in p), flat, 0))
            for v in numbers:
                n = sums[v] / max(1e-6, float(np.linalg.norm(sums[v])))
                vertex_rows.append(struct.pack("<3hB3bh", *np.round(local[v] / scale).astype(int), owner[v],
                                               *np.round(n * 127).astype(int), 0))
            mesh_rows.append(struct.pack("<4H", first_vertex, len(numbers), first_triangle, len(faces)))
    if len(triangle_rows) > 65535 or len(vertex_rows) > 65535:
        raise FormatError(f"{where}: too many triangles")

    # Animations. Those of other groups are in files of their own.
    groups = {0: source}
    count, sequence_at = source.get("2i", 164)
    sequences, blocks = [], []
    for i in range(count):
        at = sequence_at + 176 * i
        fps, flags = source.get("fi", at + 32)
        frames, = source.get("i", at + 56)
        motion, motion_bone = source.get("2i", at + 68)
        blends, block_at = source.get("2i", at + 120)
        group, = source.get("i", at + 156)
        if group not in groups:
            name = path.with_name(f"{path.stem}{group:02}.mdl")
            groups[group] = Source(name.read_bytes(), name.name)
        blocks.append(animation_block(groups[group], block_at, blends, bone_count, frames))
        sequences.append((len(blocks[-1]), fps, frames, blends, flags & 1, motion & 7, motion_bone))

    head = bytearray(HEADER)

    def add(rows):
        at = len(head)
        for row in rows:
            head.extend(row)
        head.extend(bytes(-len(head) % 4))
        return at
    at_bones = add(struct.pack("<h6b12f", b[0], *b[1], *b[2], *b[3]) for b in bones)
    at_controls = add([source.bytes(control_at, 24 * control_count)] if control_count else [])
    at_parts = add(struct.pack("<3I", *p) for p in parts)
    at_meshes, at_vertices, at_triangles = add(mesh_rows), add(vertex_rows), add(triangle_rows)
    shifts = []
    for skin in skins:
        for ref in range(refs):
            a, b = skins[0][ref], skin[ref]
            moved = (0, 0)
            if a in atlas.places and b in atlas.places:
                (xa, ya, *_), (xb, yb, *_), (sa, ta, *_), (sb, tb, *_) = atlas.places[a], atlas.places[b], atlas.boxes[a], atlas.boxes[b]
                moved = (round((xb - xa + (sa - sb) / atlas.shrink) * 16), round((yb - ya + (ta - tb) / atlas.shrink) * 16))
            shifts.append(struct.pack("<2h", *moved))
    at_skins = add(shifts)
    at_sequences = len(head)
    place = at_sequences + SEQUENCE * count
    table = []
    for size, fps, frames, blends, loops, motion, motion_bone in sequences:
        table.append(struct.pack("<2If2H4Bi", place, size, fps, frames, blends, loops, motion, 0, 0, motion_bone))
        place += size
    add(table)
    pixels = atlas.pixels(False) + atlas.pixels(True)
    struct.pack_into("<4s17If3H", head, 0, b"HLMD", VERSION, len(head), bone_count, at_bones, control_count, at_controls,
                     count, at_sequences, len(parts), at_parts, len(models), at_meshes, at_vertices, at_triangles,
                     len(skins) | refs << 16, at_skins, place, scale, atlas.width, atlas.height, len(levels))
    return bytes(head) + b"".join(blocks), pixels


def _convert(source, target):
    try:
        target.unlink(missing_ok=True)
        target.with_suffix(".tex").unlink(missing_ok=True)
        data, pixels = draw_model(source)
    except (FormatError, OSError) as error:
        return 0, f"{source.name}: {error}"
    target.write_bytes(data)
    target.with_suffix(".tex").write_bytes(pixels)
    return len(data) + len(pixels), None


def convert_drawings(valve, out, only=None, workers=None):
    """Writes OUT/<name>.hlm for each model. Returns (files, bytes, warnings)."""
    out.mkdir(parents=True, exist_ok=True)
    jobs = []
    for source in sorted((valve / "models").glob("*.mdl")):
        with source.open("rb") as file:
            start = file.read(212)
        if len(start) < 212 or start[:4] != b"IDST" or struct.unpack_from("<i", start, 204)[0] == 0:
            continue                    # texture and sequence companions
        if only is None or source.stem.lower() in only:
            jobs.append((source, out / f"{source.stem.lower()}.hlm"))
    jobs.sort(key=lambda j: -j[0].stat().st_size)
    with ProcessPoolExecutor(workers) as pool:
        results = list(pool.map(_convert, *zip(*jobs))) if jobs else []
    return (sum(size > 0 for size, _ in results), sum(size for size, _ in results),
            [warning for _, warning in results if warning])
