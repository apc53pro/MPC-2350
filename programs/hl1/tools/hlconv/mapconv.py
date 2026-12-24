"""Turn a BSP into package sections. docs/ has the record layouts."""
import numpy as np

from .bsp import FormatError
from .textures import rgb565

(PLANES, VERTS, FACES, FACE_VERTS, NODES, LEAFS, CLIPNODES, MARKS, TEXINFO, VIS, ENTITIES, SUBMODELS,
 LIGHT, TEXTURES, TEXTURE_DATA) = range(1, 16)

GEOMETRY_SECTIONS = tuple(range(PLANES, LIGHT))
TEXTURE_SECTIONS = (TEXTURES, TEXTURE_DATA)

PLANE = np.dtype([("normal", "<f4", 3), ("dist", "<f4")])
FACE = np.dtype([("plane", "<u2"), ("side", "<u2"), ("first_vert", "<u4"), ("nverts", "<u2"),
                 ("texinfo", "<u2"), ("styles", "u1", 4), ("light_ofs", "<u4"), ("light_min", "<i2", 2),
                 ("light_w", "u1"), ("light_h", "u1"), ("flags", "<u2"), ("average_rgb565", "<u2"),
                 ("zero", "<u2")])
TEXTURE = np.dtype([("name", "S16"), ("width", "<u2"), ("height", "<u2"), ("first_mip", "u1"),
                    ("mip_count", "u1"), ("flags", "<u2"), ("data_ofs", "<u4"), ("palette_ofs", "<u4")])

SKY, WATER, NOT_DRAWN, MASKED = 1, 2, 4, 8
NO_LIGHT = 0xFFFFFFFF
EMPTY = -1            # head node of a hull with no clipnodes: open space
TEX_SPECIAL = 1       # texinfo flag: no lightmap
MAX_LUXELS = 255


def texture_flags(name):
    name = name.lower()
    if name == "sky":
        return SKY
    if name in ("aaatrigger", "clip", "origin", "null"):
        return NOT_DRAWN
    if name.startswith(("!", "*", "water", "laser")):       # the same rule as Xash3D
        return WATER
    return MASKED if name.startswith("{") else 0


def _average_color(texture):
    """Mean color of the smallest mip as 0..1 RGB, ignoring transparent pixels."""
    index = np.frombuffer(texture.mips[-1], np.uint8)
    if texture.name.startswith("{") and (index != 255).any():
        index = index[index != 255]
    c = texture.palette[index].astype(int)
    return np.array([(c >> 11).mean() / 31, (c >> 5 & 63).mean() / 63, (c & 31).mean() / 31])


def _convert_faces(bsp, textures):
    source, out = bsp.faces, np.zeros(len(bsp.faces), FACE)
    for name in ("plane", "side", "texinfo", "styles"):
        out[name] = source[name]
    light = np.frombuffer(bsp.light, np.uint8)
    light = light[:len(light) // 3 * 3].reshape(-1, 3)
    flags = [texture_flags(t.name) for t in textures]
    average = [_average_color(t) for t in textures]
    index = []
    first = 0
    for i, face in enumerate(source):
        verts = bsp.face_verts(i)
        index.append(verts)
        info = bsp.texinfo[face["texinfo"]]
        tex = int(info["miptex"])
        if not 0 <= tex < len(textures):
            raise FormatError(f"{bsp.name}: face {i} has no texture")
        r = out[i]
        r["first_vert"], r["nverts"], r["flags"] = first, len(verts), flags[tex]
        first += len(verts)
        r["light_ofs"] = NO_LIGHT
        shade = np.ones(3)
        used = int((face["styles"] != 255).sum())
        if face["light_ofs"] >= 0 and used and not info["flags"] & TEX_SPECIAL and len(verts):
            # The original tools computed s and t in double, then stored floats.
            st = (bsp.verts[verts].astype(np.float64) @ info["vecs"][:, :3].T.astype(np.float64)
                  + info["vecs"][:, 3]).astype(np.float32)
            low = np.floor(st.min(0) / 16).astype(int)
            size = np.ceil(st.max(0) / 16).astype(int) - low + 1
            start, extra = divmod(int(face["light_ofs"]), 3)
            count = int(size[0] * size[1])
            if (size > MAX_LUXELS).any() or extra or start + count * used > len(light):
                raise FormatError(f"{bsp.name}: face {i} has a bad lightmap")
            r["light_ofs"], r["light_min"] = start, low
            r["light_w"], r["light_h"] = size
            shade = light[start:start + count].mean(0) / 255
        color = np.clip(np.round(average[tex] * shade * 255), 0, 255).astype(np.uint8)
        r["average_rgb565"] = int(rgb565(color))
    if first and max(map(len, index)) > 0xFFFF:
        raise FormatError(f"{bsp.name}: face with too many vertices")
    return out, np.concatenate(index).astype("<u2") if index else np.zeros(0, "<u2"), rgb565(light)


def _convert_textures(textures):
    table, data, palettes = np.zeros(len(textures), TEXTURE), bytearray(), {}
    for t in textures:
        colors = t.palette.tobytes()
        if colors not in palettes:
            palettes[colors] = len(data)
            data += colors
    for r, t in zip(table, textures):
        r["name"], r["width"], r["height"] = t.name.encode("latin-1"), t.width, t.height
        r["first_mip"], r["mip_count"], r["flags"] = t.first_mip, len(t.mips), texture_flags(t.name)
        r["data_ofs"], r["palette_ofs"] = len(data), palettes[t.palette.tobytes()]
        for mip in t.mips:
            data += mip
        data += b"\0" * (-len(data) % 4)
    return table, bytes(data)


def convert_map(bsp, textures):
    planes = np.zeros(len(bsp.planes), PLANE)
    planes["normal"], planes["dist"] = bsp.planes["normal"], bsp.planes["dist"]
    faces, face_verts, light = _convert_faces(bsp, textures)
    table, data = _convert_textures(textures)
    models = bsp.models.copy()
    clip_heads = models["head_nodes"][:, 1:]
    clip_heads[clip_heads == len(bsp.clipnodes)] = EMPTY
    text = bsp.entity_text.rstrip(b"\0") + b"\0"
    arrays = {PLANES: planes, VERTS: bsp.verts, FACES: faces, FACE_VERTS: face_verts, NODES: bsp.nodes,
              LEAFS: bsp.leafs, CLIPNODES: bsp.clipnodes, MARKS: bsp.marks, TEXINFO: bsp.texinfo,
              VIS: np.frombuffer(bsp.vis, np.uint8), ENTITIES: np.frombuffer(text, np.uint8),
              SUBMODELS: models, LIGHT: light, TEXTURES: table,
              TEXTURE_DATA: np.frombuffer(data, np.uint8)}
    return {ident: (len(a), a.tobytes()) for ident, a in arrays.items()}
