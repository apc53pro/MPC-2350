"""Read version 30 (GoldSrc) BSP files."""
import re
import struct
from dataclasses import dataclass
from pathlib import Path

import numpy as np


class FormatError(ValueError):
    """An input file is damaged or of an unsupported kind."""


PLANE = np.dtype([("normal", "<f4", 3), ("dist", "<f4"), ("type", "<i4")])
NODE = np.dtype([("plane", "<i4"), ("children", "<i2", 2), ("mins", "<i2", 3), ("maxs", "<i2", 3),
                 ("first_face", "<u2"), ("num_faces", "<u2")])
TEXINFO = np.dtype([("vecs", "<f4", (2, 4)), ("miptex", "<i4"), ("flags", "<i4")])
FACE = np.dtype([("plane", "<u2"), ("side", "<u2"), ("first_edge", "<i4"), ("num_edges", "<u2"),
                 ("texinfo", "<u2"), ("styles", "u1", 4), ("light_ofs", "<i4")])
CLIPNODE = np.dtype([("plane", "<i4"), ("children", "<i2", 2)])
LEAF = np.dtype([("contents", "<i4"), ("vis_ofs", "<i4"), ("mins", "<i2", 3), ("maxs", "<i2", 3),
                 ("first_mark", "<u2"), ("num_marks", "<u2"), ("ambient", "u1", 4)])
MODEL = np.dtype([("mins", "<f4", 3), ("maxs", "<f4", 3), ("origin", "<f4", 3), ("head_nodes", "<i4", 4),
                  ("vis_leafs", "<i4"), ("first_face", "<i4"), ("num_faces", "<i4")])

LUMPS = ("entity_text", "planes", "textures", "verts", "vis", "nodes", "texinfo", "faces", "light",
         "clipnodes", "leafs", "marks", "edges", "surfedges", "models")
RECORDS = {"planes": PLANE, "verts": np.dtype(("<f4", 3)), "nodes": NODE, "texinfo": TEXINFO,
           "faces": FACE, "clipnodes": CLIPNODE, "leafs": LEAF, "marks": np.dtype("<u2"),
           "edges": np.dtype(("<u2", 2)), "surfedges": np.dtype("<i4"), "models": MODEL}


@dataclass
class Bsp:
    name: str
    entities: list
    entity_text: bytes
    planes: np.ndarray
    textures: bytes
    verts: np.ndarray
    vis: bytes
    nodes: np.ndarray
    texinfo: np.ndarray
    faces: np.ndarray
    light: bytes
    clipnodes: np.ndarray
    leafs: np.ndarray
    marks: np.ndarray
    edges: np.ndarray
    surfedges: np.ndarray
    models: np.ndarray

    def face_verts(self, i):
        face = self.faces[i]
        first = int(face["first_edge"])
        refs = self.surfedges[first:first + int(face["num_edges"])]
        return self.edges[np.abs(refs), (refs < 0).astype(int)]


def parse_entities(text):
    """The entity list. Quoted strings may contain braces."""
    entities, current, key = [], None, None
    for quoted, brace in re.findall(r'"([^"]*)"|([{}])', text):
        if brace == "{":
            current, key = {}, None
        elif brace == "}":
            if current is not None:
                entities.append(current)
            current = None
        elif current is not None:
            if key is None:
                key = quoted
            else:
                current[key], key = quoted, None
    return entities


def load_bsp(path):
    path = Path(path)
    data = path.read_bytes()
    header = 4 + 8 * len(LUMPS)
    if len(data) < header:
        raise FormatError(f"{path}: too short for a BSP header")
    version, = struct.unpack_from("<i", data)
    if version != 30:
        raise FormatError(f"{path}: BSP version {version}, expected 30")
    fields = {}
    for i, name in enumerate(LUMPS):
        offset, size = struct.unpack_from("<ii", data, 4 + 8 * i)
        if offset < 0 or size < 0 or offset + size > len(data):
            raise FormatError(f"{path}: {name} runs past the end of the file")
        raw = data[offset:offset + size]
        if name in RECORDS:
            record = RECORDS[name]
            if size % record.itemsize:
                raise FormatError(f"{path}: {name} is not a whole number of records")
            count = size // record.itemsize
            base, shape = record.subdtype or (record, ())
            raw = np.frombuffer(raw, base).reshape((count, *shape))
        fields[name] = raw
    bsp = Bsp(name=path.stem, entities=parse_entities(fields["entity_text"].decode("latin-1")), **fields)
    _check_references(path, bsp)
    return bsp


def _check_references(path, b):
    def check(what, values, limit):
        values = np.asarray(values, dtype=np.int64)
        if values.size and (values.min() < 0 or values.max() >= limit):
            raise FormatError(f"{path}: {what} out of range")

    if not len(b.models):
        raise FormatError(f"{path}: no world model")
    faces = b.faces
    check("face plane", faces["plane"], len(b.planes))
    check("face texinfo", faces["texinfo"], len(b.texinfo))
    check("face edge", faces["first_edge"], len(b.surfedges) + 1)
    check("face edge", faces["first_edge"].astype(np.int64) + faces["num_edges"], len(b.surfedges) + 1)
    check("surfedge", np.abs(b.surfedges.astype(np.int64)), len(b.edges))
    check("edge vertex", b.edges, len(b.verts))
    check("mark surface", b.marks, len(faces))
    if not (np.isfinite(b.verts).all() and np.isfinite(b.texinfo["vecs"]).all()):
        raise FormatError(f"{path}: coordinates are not finite")

    def check_span(what, first, count, limit):
        check(what, first, limit + 1)
        check(what, first.astype(np.int64) + count, limit + 1)

    check("node plane", b.nodes["plane"], len(b.planes))
    check_span("node faces", b.nodes["first_face"], b.nodes["num_faces"], len(faces))
    children = b.nodes["children"].astype(np.int64)          # below 0: -(leaf + 1)
    check("node child", children[children >= 0], len(b.nodes))
    check("node leaf", -1 - children[children < 0], len(b.leafs))
    check("clipnode plane", b.clipnodes["plane"], len(b.planes))
    check("clipnode child", np.maximum(b.clipnodes["children"], 0), max(len(b.clipnodes), 1))
    check_span("leaf marks", b.leafs["first_mark"], b.leafs["num_marks"], len(b.marks))
    check("leaf visibility", np.maximum(b.leafs["vis_ofs"], 0), max(len(b.vis), 1))
    check_span("model faces", b.models["first_face"], b.models["num_faces"], len(faces))
    heads = b.models["head_nodes"]
    check("model head node", np.maximum(heads[:, 0], 0), max(len(b.nodes), 1))
    # One past the end is how the map compiler marks a model without a clip hull.
    check("model head clipnode", np.maximum(heads[:, 1:], 0), len(b.clipnodes) + 1)


def campaign_maps(valve):
    return sorted(p for p in (Path(valve) / "maps").glob("*.bsp") if re.match(r"(c\d|t0)a\d", p.stem))
