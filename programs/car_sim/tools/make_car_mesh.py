"""Generate the car models of car_sim (cs_car_mesh.tch) and preview images.

Three detail levels (GRAPHICS tab: YOUR CAR, OTHER CARS), each a body and a
wheel drawn four times:

  LOW     a simplified loft (four segments, eight-point rings, notched
          arches) and the 8-sided wheel;
  MEDIUM  the full loft: seven cross-sections, each a ring of ten points
          (bottom, sill, belt line, shoulder and roof edge on each side),
          closed by a front and a rear cap, with wheel wells; and a
          10-sided wheel with a black sidewall and a 5-spoke rim;
  HIGH    the MEDIUM body with open windows (the glass is gone; A, B and C
          pillars and window frames remain), a lined cabin, seats, a
          dashboard and a steering wheel; and a 12-sided wheel with a
          rounded shoulder, a rim lip and a recessed 6-spoke rim.

Car coordinates: x right, y up, z forward, metres, origin at the centre of
mass. With the static suspension compression the ground is at y = -0.50.

Every body is built on the right side and mirrored (Mesh.mirror), so it is
exactly symmetric about x = 0; only the HIGH steering wheel (left-hand drive)
is not. The wheels are round, so a turned wheel is a mirrored one.

Every face is a triangle with an outward unit normal, the plane offset
d = n . v0 (for the back-face test n . eye > d) and a base colour 0xBBGGRR.
Every material but the paint differs from it, so cs_draw_mesh() repaints
only the paint (checked below).

  python make_car_mesh.py [--preview car_preview.png]
"""
import argparse
import math
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE.parent / "cs_car_mesh.tch"

BODY = (0.80, 0.10, 0.07)      # paint
GLASS = (0.13, 0.17, 0.22)
TRIM = (0.16, 0.16, 0.17)      # bumpers, sills, underside
HEAD = (1.00, 0.95, 0.70)
TAIL = (0.95, 0.06, 0.05)
PLATE = (0.85, 0.85, 0.80)
TIRE = (0.11, 0.11, 0.12)
TREAD = (0.20, 0.20, 0.21)
RIM = (0.72, 0.73, 0.75)
HUB = (0.30, 0.30, 0.32)

WELL = (0.07, 0.07, 0.08)      # wheel well liner and inner wall
INTERIOR = (0.12, 0.11, 0.10)  # cabin lining, floor, bulkheads
PILLAR_IN = (0.10, 0.10, 0.11) # inner faces of pillars and window frames
SEAT = (0.20, 0.19, 0.18)
DASH = (0.09, 0.09, 0.10)
SIDEWALL = (0.085, 0.085, 0.095)
SILVER = (0.74, 0.75, 0.78)
SPOKE_GAP = (0.05, 0.05, 0.06)
LIP = (0.82, 0.83, 0.86)
INNER_RIM = (0.32, 0.32, 0.34)  # the wheel's inner face: steel rim and hub
SEAL = (0.06, 0.06, 0.07)      # window rubber: the reveal round each opening

# Sections, rear to front: z, then (x, y) for bottom, sill, belt, shoulder,
# roof edge (right side; the left side mirrors x). The sections at
# z = -1.76/-0.99 and 0.745/1.505 bound the rear and front wheel arches, so
# each arch lies inside one segment.
SECTIONS = [
    (-2.06, [(0.62, -0.30), (0.78, -0.22), (0.80, 0.02), (0.72, 0.16), (0.50, 0.20)]),
    (-1.76, [(0.71, -0.36), (0.87, -0.29), (0.88, 0.06), (0.81, 0.25), (0.60, 0.28)]),
    (-0.99, [(0.72, -0.37), (0.87, -0.30), (0.88, 0.08), (0.80, 0.30), (0.58, 0.76)]),
    (0.22, [(0.72, -0.37), (0.87, -0.30), (0.88, 0.08), (0.80, 0.30), (0.60, 0.82)]),
    (0.745, [(0.72, -0.37), (0.87, -0.30), (0.88, 0.07), (0.82, 0.28), (0.66, 0.31)]),
    (1.505, [(0.70, -0.34), (0.86, -0.27), (0.87, 0.04), (0.79, 0.21), (0.58, 0.24)]),
    (2.06, [(0.60, -0.30), (0.76, -0.24), (0.78, -0.04), (0.68, 0.06), (0.46, 0.09)]),
]
# Materials per segment (between section i and i+1): side faces
# (sill-belt, belt-shoulder), greenhouse side (shoulder-roof edge), top
# (roof edge to roof edge); and the wheel arch the segment holds, if any:
# (axle z, arch radius, inner wall x).
SEGMENTS = [
    ("tail", BODY, BODY, BODY, None),
    ("rear window", BODY, GLASS, GLASS, (-1.375, 0.385, 0.62)),
    ("roof", BODY, GLASS, BODY, None),
    ("windshield", BODY, GLASS, GLASS, None),
    ("hood", BODY, BODY, BODY, (1.125, 0.38, 0.52)),
    ("nose", BODY, BODY, BODY, None),
]
ARCH_Y = -0.19          # arch centre: the static wheel centre
ARCH_STEPS = 4          # arc segments over the half circle

WHEEL_RADIUS = 0.31
WHEEL_WIDTH = 0.22              # LOW wheel
WHEEL_SIDES = 8
TYRE_WIDTH = 0.205              # MEDIUM and HIGH wheels: the physics tyre's width
RIM_RADIUS = 0.215              # sidewall from WHEEL_RADIUS down to here

# HIGH greenhouse and cabin: a shell SHELL thick. Its inner surface is the
# body's surface moved SHELL towards (0, SHELL_CENTRE_Y) in each section, so
# neighbouring inner faces share their edges. The cabin runs from section 2
# (z = -0.99, the rear bulkhead) to section 4 (z = 0.745, the firewall).
SHELL = 0.035
SHELL_CENTRE_Y = 0.15
CABIN_FIRST, CABIN_LAST = 2, 4
B_PILLAR = (-0.42, -0.32)       # z range of the B pillar


def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def norm(a):
    l = math.sqrt(dot(a, a))
    return (a[0] / l, a[1] / l, a[2] / l)


class Mesh:
    def __init__(self, name):
        self.name = name
        self.v = []
        self.f = []   # (a, b, c, colour)
        self.symmetric = None   # faces before this one mirror each other (None: all)

    def vertex(self, p):
        p = tuple(round(c, 4) for c in p)
        if p in self.v:
            return self.v.index(p)
        self.v.append(p)
        return len(self.v) - 1

    def tri(self, a, b, c, colour, outward):
        """Adds a triangle, wound so that its normal points along outward."""
        ia, ib, ic = self.vertex(a), self.vertex(b), self.vertex(c)
        n = cross(sub(self.v[ib], self.v[ia]), sub(self.v[ic], self.v[ia]))
        if dot(n, n) < 1e-12:
            return          # degenerate (collapsed points)
        if dot(n, outward) < 0:
            ib, ic = ic, ib
        self.f.append((ia, ib, ic, colour))

    def quad(self, a, b, c, d, colour, outward):
        """A quad as two triangles. A warped one folds along the diagonal
        that makes it bulge outward, never dent inward."""
        n = cross(sub(b, a), sub(c, a))
        height = dot(n, sub(d, a))
        if (height if dot(n, outward) >= 0 else -height) > 1e-9:
            a, b, c, d = b, c, d, a
        self.tri(a, b, c, colour, outward)
        self.tri(a, c, d, colour, outward)

    def mirror(self):
        """Makes the faces so far mirror each other exactly: the right half
        (x > 0) replaces the left one. Faces across x = 0 stay: they are flat
        panels, level from side to side. Without this, a warped quad's two
        triangles fold along one diagonal on the right and along the other
        on the left."""
        kept = []
        for a, b, c, colour in self.f:
            pts = [self.v[i] for i in (a, b, c)]
            low, high = min(p[0] for p in pts), max(p[0] for p in pts)
            if low < 0.0 and high <= 0.0:
                continue
            kept.append((pts, colour))
            if low >= 0.0:
                flipped = [(0.0 - p[0], p[1], p[2]) for p in pts]
                kept.append(([flipped[0], flipped[2], flipped[1]], colour))
        self.v, self.f = [], []
        for pts, colour in kept:
            a, b, c = (self.vertex(p) for p in pts)
            self.f.append((a, b, c, colour))
        self.symmetric = len(self.f)

    def faces(self):
        out = []
        for a, b, c, colour in self.f:
            n = norm(cross(sub(self.v[b], self.v[a]), sub(self.v[c], self.v[a])))
            out.append((a, b, c, colour, n, dot(n, self.v[a])))
        return out


def ring(section):
    """The ten points of a section, right side bottom to roof, then left."""
    z, pts = section
    right = [(x, y, z) for x, y in pts]
    left = [(-x, y, z) for x, y in reversed(pts)]
    return right + left


def ear_clip(pts2):
    """Triangulates a simple polygon given as 2D points; returns index triples."""
    n = len(pts2)
    area = sum(pts2[i][0] * pts2[(i + 1) % n][1] - pts2[(i + 1) % n][0] * pts2[i][1] for i in range(n))
    idx = list(range(n)) if area > 0 else list(reversed(range(n)))

    def cross2(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])

    tris = []
    while len(idx) > 3:
        for i in range(len(idx)):
            a, b, c = idx[i - 1], idx[i], idx[(i + 1) % len(idx)]
            pa, pb, pc = pts2[a], pts2[b], pts2[c]
            if cross2(pa, pb, pc) <= 1e-9:
                continue
            inside = False
            for j in idx:
                if j in (a, b, c):
                    continue
                q = pts2[j]
                if cross2(pa, pb, q) >= 0 and cross2(pb, pc, q) >= 0 and cross2(pc, pa, q) >= 0:
                    inside = True
                    break
            if inside:
                continue
            tris.append((a, b, c))
            idx.pop(i)
            break
        else:
            raise ValueError("polygon is not simple")
    tris.append(tuple(idx))
    return tris


def polygon(m, pts, colour, outward, axes):
    """Adds the planar-ish polygon pts (3D), triangulated in the given axes."""
    for a, b, c in ear_clip([(p[axes[0]], p[axes[1]]) for p in pts]):
        m.tri(pts[a], pts[b], pts[c], colour, outward)


def side_x(profile, y):
    """x of the body side at height y, along bottom-sill-belt-shoulder."""
    for (x0, y0), (x1, y1) in zip(profile, profile[1:]):
        if y0 <= y <= y1:
            return x0 + (x1 - x0) * (y - y0) / (y1 - y0)
    raise ValueError(y)


def wheel_well(m, sec0, sec1, arch, sign):
    """A wheel well on the side sign (+1 right, -1 left) of the segment
    between sections sec0 and sec1: the side panel above an arch opening, a
    dark liner along the arch and down its front and back edges, and a dark
    inner wall, so the wheel shows and the inside of the body does not."""
    zc, radius, x_in = arch
    z0, p0 = sec0[0], sec0[1][:4]
    z1, p1 = sec1[0], sec1[1][:4]
    assert abs(zc - radius - z0) < 1e-6 and abs(zc + radius - z1) < 1e-6

    def profile_at(z):
        t = (z - z0) / (z1 - z0)
        return [(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t) for a, b in zip(p0, p1)]

    arc = []          # front (z1) over the top to the back (z0)
    for k in range(ARCH_STEPS + 1):
        th = math.pi * k / ARCH_STEPS
        z = zc + radius * math.cos(th)
        y = ARCH_Y + radius * math.sin(th)
        arc.append((side_x(profile_at(z), y) * sign, y, z))
    inner = [(x_in * sign, p[1], p[2]) for p in arc]
    # Side panel above the arch, up to the shoulder line.
    t0, h0 = (p0[2][0] * sign, p0[2][1], z0), (p0[3][0] * sign, p0[3][1], z0)
    t1, h1 = (p1[2][0] * sign, p1[2][1], z1), (p1[3][0] * sign, p1[3][1], z1)
    polygon(m, arc + [t0, h0, h1, t1], BODY, (sign, 0.0, 0.0), (2, 1))
    # Liner under the arch, facing the wheel.
    for k in range(ARCH_STEPS):
        a, b = arc[k], arc[k + 1]
        mid = ((a[1] + b[1]) * 0.5, (a[2] + b[2]) * 0.5)
        m.quad(a, b, inner[k + 1], inner[k], WELL, (0.0, ARCH_Y - mid[0], zc - mid[1]))
    # Front and back edges of the opening, from the arch down to the bottom.
    for p, z, face, a, ai in ((p1, z1, -1.0, arc[0], inner[0]), (p0, z0, 1.0, arc[-1], inner[-1])):
        b, sill = (p[0][0] * sign, p[0][1], z), (p[1][0] * sign, p[1][1], z)
        polygon(m, [a, sill, b, (x_in * sign, p[0][1], z), ai], WELL, (0.0, 0.0, face), (0, 1))
    # Inner wall.
    polygon(m, [(x_in * sign, p1[0][1], z1)] + inner + [(x_in * sign, p0[0][1], z0)], WELL,
            (sign, 0.0, 0.0), (2, 1))


def bilinear(q, s, t):
    """Point (s, t) of quad q = (a, b, c, d): s runs a->b (and d->c), t a->d."""
    a, b, c, d = q
    return tuple((1 - t) * ((1 - s) * a[j] + s * b[j]) + t * ((1 - s) * d[j] + s * c[j]) for j in range(3))


def dist(a, b):
    return math.sqrt(dot(sub(a, b), sub(a, b)))


def inner_pt(p):
    """Point p of the body surface moved SHELL into the car (see SHELL)."""
    dx, dy = -p[0], SHELL_CENTRE_Y - p[1]
    length = math.hypot(dx, dy)
    return (p[0] + SHELL * dx / length, p[1] + SHELL * dy / length, p[2])


def neg(v):
    return (-v[0], -v[1], -v[2])


def thick_quad(m, q, qi, colour, inside, outward):
    """A shell panel: its outer face on q, its inner face on qi."""
    m.quad(*q, colour, outward)
    m.quad(*qi, inside, neg(outward))


def window(m, q, qi, ws, wt, posts, outward):
    """Glass quad q (inner surface qi) becomes an opening in a frame: ws =
    (frame width at s = 0, at s = 1), wt = (at t = 0, at t = 1), in metres
    (0: open, the neighbouring opening continues), posts = t ranges of solid
    posts across it. Frames are SHELL thick: paint outside, dark inside, and
    a reveal (the window rubber) joins them round every framed edge, so no
    edge of the opening shows the inside of the shell."""
    a, b, c, d = q
    tlen = (dist(a, d) + dist(b, c)) * 0.5
    # The side strips are ws metres wide along each end edge (not a mean
    # fraction), so a strip meets its neighbour's in the next quad exactly.
    lab, ldc = dist(a, b), dist(d, c)

    def edge_s(k, t):
        """s of side boundary k (0: s = 0, 1: inner edge of the first strip,
        2: inner edge of the second, 3: s = 1) at t."""
        if k == 0:
            return 0.0
        if k == 3:
            return 1.0
        w = ws[0] if k == 1 else ws[1]
        f = (w / lab) * (1.0 - t) + (w / ldc) * t
        return f if k == 1 else 1.0 - f

    def at(qq, k, t):
        return bilinear(qq, edge_s(k, t), t)
    solid = [(0.0, wt[0] / tlen)] + list(posts) + [(1.0 - wt[1] / tlen, 1.0)]
    # Side strips are cut wherever a post or an opening starts or ends, so
    # every edge of the frame meets exactly one other edge.
    cuts = sorted({v for span in solid for v in span})
    rects = [(k, k + 1, ta, tb) for k in (0, 2) for ta, tb in zip(cuts, cuts[1:])]
    rects += [(1, 2, ta, tb) for ta, tb in solid]
    for ka, kb, ta, tb in rects:
        if (ka, kb) == (0, 1) and ws[0] <= 0.0 or (ka, kb) == (2, 3) and ws[1] <= 0.0 or tb - ta < 1e-6:
            continue
        corners = ((ka, ta), (kb, ta), (kb, tb), (ka, tb))
        thick_quad(m, [at(q, k, v) for k, v in corners], [at(qi, k, v) for k, v in corners],
                   BODY, PILLAR_IN, outward)
    for (_, ta), (tb, _) in zip(solid, solid[1:]):
        if tb - ta < 1e-6:
            continue
        centre = bilinear(q, 0.5, (ta + tb) * 0.5)
        edges = []
        if ta > 1e-6:
            edges.append(((1, ta), (2, ta)))
        if tb < 1.0 - 1e-6:
            edges.append(((1, tb), (2, tb)))
        if ws[0] > 0.0:
            edges.append(((1, ta), (1, tb)))
        if ws[1] > 0.0:
            edges.append(((2, ta), (2, tb)))
        for e0, e1 in edges:
            o0, o1 = at(q, *e0), at(q, *e1)
            mid = tuple((o0[j] + o1[j]) * 0.5 for j in range(3))
            m.quad(o0, o1, at(qi, *e1), at(qi, *e0), SEAL, sub(centre, mid))


def box(m, centre, half, colour, bottom=False):
    """An axis-aligned box (no bottom face unless asked)."""
    cx, cy, cz = centre
    hx, hy, hz = half
    x0, x1, y0, y1, z0, z1 = cx - hx, cx + hx, cy - hy, cy + hy, cz - hz, cz + hz
    m.quad((x0, y1, z0), (x1, y1, z0), (x1, y1, z1), (x0, y1, z1), colour, (0, 1, 0))
    m.quad((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), colour, (0, 0, 1))
    m.quad((x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0), colour, (0, 0, -1))
    m.quad((x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1), colour, (1, 0, 0))
    m.quad((x0, y0, z0), (x0, y1, z0), (x0, y1, z1), (x0, y0, z1), colour, (-1, 0, 0))
    if bottom:
        m.quad((x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), colour, (0, -1, 0))


def plate(m, z):
    """The number plate on the tail cap at z: a 5 mm slab, not a decal."""
    box(m, (0.0, -0.04, z - 0.0025), (0.26, 0.06, 0.0025), PLATE, bottom=True)


def steering_wheel(m, centre, radius, inner, thickness, colour, n=8):
    """A rim of n segments with a square section, facing the driver (-z),
    its top leaning 25 degrees towards him."""
    cx, cy, cz = centre
    tilt = math.radians(25.0)
    up = (0.0, math.cos(tilt), -math.sin(tilt))
    face = (0.0, math.sin(tilt), math.cos(tilt))   # forwards

    def rim(r, k, off):
        a = 2.0 * math.pi * k / n
        return (cx + r * math.cos(a) + off * face[0],
                cy + r * math.sin(a) * up[1] + off * face[1],
                cz + r * math.sin(a) * up[2] + off * face[2])
    h = thickness * 0.5
    for k in range(n):
        a = 2.0 * math.pi * (k + 0.5) / n
        radial = (math.cos(a), math.sin(a) * up[1], math.sin(a) * up[2])
        m.quad(rim(radius, k, -h), rim(radius, k + 1, -h), rim(inner, k + 1, -h), rim(inner, k, -h), colour, neg(face))
        m.quad(rim(radius, k, h), rim(radius, k + 1, h), rim(inner, k + 1, h), rim(inner, k, h), colour, face)
        m.quad(rim(radius, k, -h), rim(radius, k + 1, -h), rim(radius, k + 1, h), rim(radius, k, h), colour, radial)
        m.quad(rim(inner, k, -h), rim(inner, k + 1, -h), rim(inner, k + 1, h), rim(inner, k, h), colour, neg(radial))


def wall(m, r, ks, outward):
    """A flat wall across the cabin between ring r's points ks (right side)
    and their mirrors, in level strips."""
    for k, k1 in zip(ks, ks[1:]):
        m.quad(r[k], r[k1], r[9 - k1], r[9 - k], INTERIOR, outward)


def cabin(m, inner):
    """The HIGH body's cabin, closing the shell: the floor between the inner
    sills, the rear bulkhead up to the shoulders with the parcel shelf and
    its back wall under the rear window, the firewall up to the windshield,
    then a dashboard, two seats and a rear bench, all closed boxes. inner =
    the inner rings."""
    # Ring indices: 0 b, 1 s, 2 t, 3 h, 4 r, 5 r', 6 h', 7 t', 8 s', 9 b'.
    for i in range(CABIN_FIRST, CABIN_LAST):
        r0, r1 = inner[i], inner[i + 1]
        m.quad(r0[1], r0[8], r1[8], r1[1], INTERIOR, (0, 1, 0))
    back, front = inner[CABIN_FIRST], inner[CABIN_LAST]
    wall(m, back, (1, 2, 3), (0, 0, 1))
    wall(m, front, (1, 2, 3, 4), (0, 0, -1))
    # Behind the bulkhead: the shelf between the C pillars' inner faces, and
    # the wall under the rear window's lower frame.
    tail = inner[CABIN_FIRST - 1]
    m.quad(tail[3], tail[6], back[6], back[3], INTERIOR, (0, 1, 0))
    wall(m, tail, (3, 4), (0, 0, 1))
    floor = back[1][1]
    zf, zb = front[0][2], back[0][2]
    top = front[3][1] - 0.04
    box(m, (0.0, (0.04 + top) * 0.5, zf - 0.17), (0.74, (top - 0.04) * 0.5, 0.16), DASH, bottom=True)
    for sg in (1.0, -1.0):
        box(m, (0.38 * sg, (floor - 0.11) * 0.5, -0.22), (0.21, (-0.11 - floor) * 0.5, 0.25), SEAT, bottom=True)
        box(m, (0.38 * sg, 0.08, -0.52), (0.21, 0.30, 0.06), SEAT, bottom=True)
    box(m, (0.0, (floor - 0.11) * 0.5, zb + 0.21), (0.62, (-0.11 - floor) * 0.5, 0.19), SEAT, bottom=True)
    box(m, (0.0, 0.07, zb + 0.055), (0.62, 0.29, 0.045), SEAT, bottom=True)


# Window rules of the HIGH body, per (segment, ring edge): ("solid",) or
# ("window", (ws at s=0, at s=1), (wt at t=0, at t=1), posts in z). On the
# right side (edge 3) s runs shoulder -> roof edge; the left (edge 5) runs
# roof edge -> shoulder; on the top (edge 4) right -> left. t runs rear ->
# front.
GLASS_RULES = {
    ("rear window", 3): ("solid",),                                   # C pillar
    ("rear window", 4): ("window", (0.10, 0.10), (0.04, 0.04), ()),   # rear window
    ("roof", 3): ("window", (0.03, 0.05), (0.03, 0.0), (B_PILLAR,)),  # door windows, B pillar
    ("windshield", 3): ("window", (0.03, 0.05), (0.0, 0.01), ()),     # front of the front window
    ("windshield", 4): ("window", (0.08, 0.08), (0.05, 0.03), ()),    # windshield, A pillars
}


def body_mesh(level="mid"):
    if level == "low":
        return low_body_mesh()
    m = Mesh("body" + level)
    rings = [ring(sec) for sec in SECTIONS]
    inner = [[inner_pt(p) for p in r] for r in rings]
    for i, (name, side, glass, top, arch) in enumerate(SEGMENTS):
        r0, r1 = rings[i], rings[i + 1]
        zc = (SECTIONS[i][0] + SECTIONS[i + 1][0]) * 0.5
        for k in range(10):
            # Ring edges: 0 b-s, 1 s-t, 2 t-h, 3 h-r, 4 r-r', 5 r'-h', 6 h'-t',
            # 7 t'-s', 8 s'-b', 9 b'-b (underside). In an arch segment the
            # sides below the shoulder are the wheel wells, and the underside
            # runs between the inner walls.
            if arch and k in (0, 1, 2, 6, 7, 8, 9):
                continue
            k1 = (k + 1) % 10
            a, b, c, d = r0[k], r0[k1], r1[k1], r1[k]
            qi = (inner[i][k], inner[i][k1], inner[i + 1][k1], inner[i + 1][k])
            mid = [(a[j] + b[j] + c[j] + d[j]) * 0.25 for j in range(3)]
            outward = sub(mid, (0.0, 0.10, zc))
            colour = {0: TRIM, 1: side, 2: side, 3: glass, 4: top, 5: glass,
                      6: side, 7: side, 8: TRIM, 9: TRIM}[k]
            if name in ("tail", "nose") and k in (0, 8):
                colour = TRIM
            if level == "high" and colour == GLASS:
                rule = GLASS_RULES[(name, 3 if k == 5 else k)]
                if rule[0] == "solid":
                    thick_quad(m, (a, b, c, d), qi, BODY, PILLAR_IN, outward)
                else:
                    ws, wt, posts = rule[1], rule[2], rule[3]
                    if k == 5:
                        ws = (ws[1], ws[0])
                    zs0, zs1 = a[2], d[2]
                    tp = [((za - zs0) / (zs1 - zs0), (zb - zs0) / (zs1 - zs0)) for za, zb in posts]
                    window(m, (a, b, c, d), qi, ws, wt, tp, outward)
                continue
            m.quad(a, b, c, d, colour, outward)
            # The cabin's walls: door insides below the shoulders, headliner.
            if level == "high" and CABIN_FIRST <= i < CABIN_LAST and k in (1, 2, 4, 6, 7):
                m.quad(*qi, INTERIOR, neg(outward))
        if arch:
            x_in = arch[2]
            y0, y1 = SECTIONS[i][1][0][1], SECTIONS[i + 1][1][0][1]
            z0, z1 = SECTIONS[i][0], SECTIONS[i + 1][0]
            m.quad((-x_in, y0, z0), (x_in, y0, z0), (x_in, y1, z1), (-x_in, y1, z1), TRIM, (0, -1, 0))
            for sign in (1.0, -1.0):
                wheel_well(m, SECTIONS[i], SECTIONS[i + 1], arch, sign)
    # Caps: each end ring, with lights and a plate.
    for end, sign in ((0, -1.0), (len(rings) - 1, 1.0)):
        r = rings[end]
        z = SECTIONS[end][0]
        outward = (0.0, 0.0, sign)
        lamp = HEAD if sign > 0 else TAIL
        # Ring indices: 0 b, 1 s, 2 t, 3 h, 4 r, 5 r', 6 h', 7 t', 8 s', 9 b'.
        m.quad(r[0], r[1], r[8], r[9], TRIM, outward)          # bumper
        m.quad(r[1], r[2], r[7], r[8], TRIM, outward)
        if sign < 0:   # number plate
            plate(m, z)
        # Lamps: t, h on each side to the centre.
        m.quad(r[2], r[3], (0.30, r[3][1], z), (0.30, r[2][1], z), lamp, outward)
        m.quad(r[7], r[6], (-0.30, r[6][1], z), (-0.30, r[7][1], z), lamp, outward)
        m.quad((0.30, r[2][1], z), (0.30, r[3][1], z), (-0.30, r[6][1], z), (-0.30, r[7][1], z),
               TRIM if sign > 0 else BODY, outward)
        m.quad(r[3], r[4], r[5], r[6], BODY, outward)          # top band
    # Rear spoiler: a thin wedge on the trunk lid.
    zr0, zr1, y0, y1, w = -2.02, -1.80, 0.25, 0.34, 0.74
    m.quad((-w, y1, zr0), (w, y1, zr0), (w, y1, zr1), (-w, y1, zr1), TRIM, (0, 1, 0))
    m.quad((-w, y0, zr0), (w, y0, zr0), (w, y1, zr0), (-w, y1, zr0), TRIM, (0, 0, -1))
    m.quad((-w, y0, zr1), (w, y0, zr1), (w, y1, zr1), (-w, y1, zr1), TRIM, (0, -0.3, 1))
    m.quad((-w, y0, zr0), (w, y0, zr0), (w, y0, zr1), (-w, y0, zr1), TRIM, (0, -1, 0))
    for sg in (1.0, -1.0):
        m.quad((w * sg, y0, zr0), (w * sg, y1, zr0), (w * sg, y1, zr1), (w * sg, y0, zr1), TRIM, (sg, 0, 0))
    # Mirrors: a small wedge on each door, just ahead of the windshield base.
    for sg in (1.0, -1.0):
        x0, x1, zm, ym = 0.84 * sg, 0.98 * sg, 0.86, 0.36
        # A stalk from inside the door's top edge, and the housing on it.
        box(m, (0.80 * sg, ym - 0.06, zm - 0.04), (0.06, 0.025, 0.025), TRIM, bottom=True)
        box(m, (0.91 * sg, ym, zm - 0.05), (0.06, 0.055, 0.045), BODY, bottom=True)
    if level == "high":
        cabin(m, inner)
    m.mirror()
    if level == "high":
        # Left-hand drive: the one thing not mirrored.
        steering_wheel(m, (-0.38, 0.14, 0.30), 0.18, 0.145, 0.03, DASH)
    return m


# LOW: sections at the tail, the rear and front roof corners, the windshield
# base and the nose; rings of eight points (bottom, belt, shoulder, roof
# edge on each side). The two end segments hold the axles and get notches.
LOW_SECTIONS = [0, 2, 3, 4, 6]
LOW_SEGMENTS = [   # side, greenhouse side, top
    ("tail", BODY, GLASS, GLASS),
    ("roof", BODY, GLASS, BODY),
    ("windshield", BODY, GLASS, GLASS),
    ("nose", BODY, BODY, BODY),
]
LOW_ARCHES = {0: (-1.375, 0.385, 0.62), 3: (1.125, 0.38, 0.52)}


def low_ring(section):
    z, pts = section
    keep = [pts[0], pts[2], pts[3], pts[4]]
    return [(x, y, z) for x, y in keep] + [(-x, y, z) for x, y in reversed(keep)]


def low_body_mesh():
    m = Mesh("bodylow")
    secs = [SECTIONS[i] for i in LOW_SECTIONS]
    rings = [low_ring(sec) for sec in secs]
    for i, (name, side, glass, top) in enumerate(LOW_SEGMENTS):
        r0, r1 = rings[i], rings[i + 1]
        z0, z1 = secs[i][0], secs[i + 1][0]
        zc = (z0 + z1) * 0.5
        arch = LOW_ARCHES.get(i)
        for k in range(8):
            # Edges: 0 b-t, 1 t-h, 2 h-r, 3 r-r', 4 r'-h', 5 h'-t', 6 t'-b', 7 b'-b.
            k1 = (k + 1) % 8
            a, b, c, d = r0[k], r0[k1], r1[k1], r1[k]
            mid = [(a[j] + b[j] + c[j] + d[j]) * 0.25 for j in range(3)]
            outward = sub(mid, (0.0, 0.10, zc))
            colour = {0: side, 1: side, 2: glass, 3: top, 4: glass, 5: side, 6: side, 7: TRIM}[k]
            if arch and k in (0, 6):
                # Notch: the side below the belt, cut around the wheel, and a
                # dark wall inside it.
                za, zb = arch[0] - arch[1], arch[0] + arch[1]
                lo, hi = (a, b) if k == 0 else (b, a)          # bottom, belt at z0
                lo1, hi1 = (d, c) if k == 0 else (c, d)        # at z1

                def at(p, q, z):
                    t = (z - z0) / (z1 - z0)
                    return tuple(p[j] + (q[j] - p[j]) * t for j in range(3))
                for zA, zB in ((z0, za), (zb, z1)):
                    if zB - zA > 1e-6:
                        m.quad(at(lo, lo1, zA), at(hi, hi1, zA), at(hi, hi1, zB), at(lo, lo1, zB), side, outward)
                sg = 1.0 if k == 0 else -1.0
                yb, yt = at(lo, lo1, arch[0])[1], at(hi, hi1, arch[0])[1]
                xw = arch[2] * sg
                m.quad((xw, yb, za), (xw, yt, za), (xw, yt, zb), (xw, yb, zb), WELL, (sg, 0, 0))
                continue
            m.quad(a, b, c, d, colour, outward)
    for end, sign in ((0, -1.0), (len(rings) - 1, 1.0)):
        r = rings[end]
        z = secs[end][0]
        outward = (0.0, 0.0, sign)
        lamp = HEAD if sign > 0 else TAIL
        # Ring indices: 0 b, 1 t, 2 h, 3 r, 4 r', 5 h', 6 t', 7 b'.
        m.quad(r[0], r[1], r[6], r[7], TRIM, outward)
        m.quad(r[1], r[2], (0.30, r[2][1], z), (0.30, r[1][1], z), lamp, outward)
        m.quad(r[6], r[5], (-0.30, r[5][1], z), (-0.30, r[6][1], z), lamp, outward)
        m.quad((0.30, r[1][1], z), (0.30, r[2][1], z), (-0.30, r[5][1], z), (-0.30, r[6][1], z),
               TRIM if sign > 0 else BODY, outward)
        m.quad(r[2], r[3], r[4], r[5], BODY, outward)
        if sign < 0:
            plate(m, z)
    m.mirror()
    return m


def wheel_mesh():
    """LOW: one wheel centred at the origin, axle along x, outer face at +x."""
    m = Mesh("wheellow")
    h = WHEEL_WIDTH * 0.5
    pts = []
    for k in range(WHEEL_SIDES):
        a = 2.0 * math.pi * (k + 0.5) / WHEEL_SIDES
        pts.append((math.cos(a) * WHEEL_RADIUS, math.sin(a) * WHEEL_RADIUS))
    for k in range(WHEEL_SIDES):
        k1 = (k + 1) % WHEEL_SIDES
        (y0, z0), (y1, z1) = pts[k], pts[k1]
        mid = ((y0 + y1) * 0.5, (z0 + z1) * 0.5)
        m.quad((-h, y0, z0), (h, y0, z0), (h, y1, z1), (-h, y1, z1),
               TIRE if k % 2 else TREAD, (0.0, mid[0], mid[1]))
    # Outer face: tyre sidewall ring is implied; a rim fan with alternating
    # spokes so the spin shows, around a hub point.
    hub = (h + 0.02, 0.0, 0.0)
    for k in range(WHEEL_SIDES):
        k1 = (k + 1) % WHEEL_SIDES
        (y0, z0), (y1, z1) = pts[k], pts[k1]
        m.tri(hub, (h, y0, z0), (h, y1, z1), RIM if k % 2 else HUB, (1.0, 0.0, 0.0))
    # Inner face: one dark fan, dished towards the hub.
    fan(m, WHEEL_SIDES, -h, WHEEL_RADIUS, -h + 0.03, INNER_RIM, face=-1.0)
    return m


def ring_pts(n, r, phase=0.5):
    return [(math.cos(2 * math.pi * (k + phase) / n) * r, math.sin(2 * math.pi * (k + phase) / n) * r)
            for k in range(n)]


def band(m, n, x0, r0, x1, r1, colour, alt=None, face=1.0):
    """A ring of n quads from radius r0 at x0 to r1 at x1, facing away from
    the axle where r0 == r1 (r0 > 0 tread), along x * face where x0 == x1,
    and outwards across a slope otherwise; alt alternates the colour."""
    a, b = ring_pts(n, r0), ring_pts(n, r1)
    for k in range(n):
        k1 = (k + 1) % n
        my, mz = (a[k][0] + a[k1][0]) * 0.5, (a[k][1] + a[k1][1]) * 0.5
        l = math.hypot(my, mz)
        radial = (0.0, my / l, mz / l)
        if abs(x1 - x0) < 1e-9:
            out = (face, 0.0, 0.0)
        else:
            # Normal of the cone in the (x, r) plane: (-(r1 - r0), x1 - x0),
            # oriented by the sign of the slope's outward side.
            nx, nr = -(r1 - r0), (x1 - x0)
            if nx < 0.0 or (abs(nx) < 1e-9 and nr < 0.0):
                nx, nr = -nx, -nr
            out = (nx, radial[1] * nr, radial[2] * nr)
        c = colour if alt is None or k % 2 == 0 else alt
        m.quad((x0, a[k][0], a[k][1]), (x0, a[k1][0], a[k1][1]), (x1, b[k1][0], b[k1][1]), (x1, b[k][0], b[k][1]),
               c, out)


def tread(m, n, x0, x1, r, colour):
    p = ring_pts(n, r)
    for k in range(n):
        (y0, z0), (y1, z1) = p[k], p[(k + 1) % n]
        m.quad((x0, y0, z0), (x1, y0, z0), (x1, y1, z1), (x0, y1, z1), colour, (0, (y0 + y1) / 2, (z0 + z1) / 2))


def fan(m, n, x, r, hub_x, colour, alt=None, face=1.0):
    p = ring_pts(n, r)
    for k in range(n):
        k1 = (k + 1) % n
        c = colour if alt is None or k % 2 == 0 else alt
        m.tri((hub_x, 0, 0), (x, p[k][0], p[k][1]), (x, p[k1][0], p[k1][1]), c, (face, 0, 0))


def inner_face(m, n, h):
    """A wheel's inner face at x = -h: the tyre's sidewall, then the rim
    dished 40 mm towards the hub; plainer than the outer face, which the
    car shows."""
    band(m, n, -h, WHEEL_RADIUS, -h, RIM_RADIUS, SIDEWALL, face=-1.0)
    fan(m, n, -h, RIM_RADIUS, -h + 0.04, INNER_RIM, face=-1.0)


def wheel_mid_mesh():
    """MEDIUM: 10 sides; black tread and sidewall, a 5-spoke rim (silver
    spokes, dark gaps)."""
    m = Mesh("wheelmid")
    n, h = 10, TYRE_WIDTH * 0.5
    tread(m, n, -h, h, WHEEL_RADIUS, TIRE)
    band(m, n, h, WHEEL_RADIUS, h, RIM_RADIUS, SIDEWALL)
    fan(m, n, h, RIM_RADIUS, h + 0.03, SILVER, SPOKE_GAP)
    inner_face(m, n, h)
    return m


def wheel_high_mesh():
    """HIGH: 12 sides; a rounded outer shoulder, black sidewall, a bright rim
    lip and a 6-spoke rim recessed 30 mm, dished to the hub."""
    m = Mesh("wheelhigh")
    n, h = 12, TYRE_WIDTH * 0.5
    tread(m, n, -h, h - 0.03, WHEEL_RADIUS, TIRE)
    band(m, n, h - 0.03, WHEEL_RADIUS, h, WHEEL_RADIUS - 0.03, TIRE)     # shoulder
    band(m, n, h, WHEEL_RADIUS - 0.03, h, RIM_RADIUS, SIDEWALL)
    band(m, n, h, RIM_RADIUS, h, 0.195, LIP)
    # Barrel: the wall of the recess, seen from outside, faces the axle.
    a = ring_pts(n, 0.195)
    for k in range(n):
        k1 = (k + 1) % n
        my, mz = (a[k][0] + a[k1][0]) * 0.5, (a[k][1] + a[k1][1]) * 0.5
        m.quad((h, a[k][0], a[k][1]), (h, a[k1][0], a[k1][1]), (h - 0.03, a[k1][0], a[k1][1]),
               (h - 0.03, a[k][0], a[k][1]), SPOKE_GAP, (0.0, -my, -mz))
    fan(m, n, h - 0.03, 0.195, h - 0.005, SILVER, SPOKE_GAP)
    inner_face(m, n, h)
    return m


def colour_word(c):
    r, g, b = (max(0, min(255, int(round(v * 255)))) for v in c)
    return b << 16 | g << 8 | r


LEVELS = [("LOW", "bodylow", "wheellow"), ("MEDIUM", "bodymid", "wheelmid"), ("HIGH", "bodyhigh", "wheelhigh")]


def emit(meshes):
    """Writes every mesh; returns {level: body + 4 wheels triangles}."""
    lines = ["// Generated by tools/make_car_mesh.py -- do not edit.",
             "// Car coordinates: x right, y up, z forward, metres, origin at the",
             "// centre of mass. Faces: vertex indices, outward normal, plane offset",
             "// d = n . v0 (visible from eye e when n . e > d), colour 0xBBGGRR.",
             "// CS_HOT: on-chip SRAM in the NARM build (every frame reads them).", ""]
    by_name = {m.name: m for m in meshes}
    totals = {}
    for level, body, wheel in LEVELS:
        totals[level] = len(by_name[body].f) + 4 * len(by_name[wheel].f)
    lines.append("// Detail levels (body + 4 wheels): " +
                 ", ".join(f"{lv} {totals[lv]}" for lv, _, _ in LEVELS) + " triangles.")
    # Level numbers (CS_LEVEL_LOW/MEDIUM/HIGH) live in cs_detail.tch.
    lines.append(f"#define CS_CAR_MAX_BODY_VERTICES {max(len(by_name[b].v) for _, b, _ in LEVELS)}")
    lines.append(f"#define CS_CAR_MAX_WHEEL_VERTICES {max(len(by_name[w].v) for _, _, w in LEVELS)}")
    lines.append("")
    for m in meshes:
        faces = m.faces()
        assert len(m.v) <= 65535, m.name   # unsigned short indices
        up = m.name.upper()
        cap = m.name.capitalize()
        lines.append(f"#define CS_{up}_VERTICES {len(m.v)}")
        lines.append(f"#define CS_{up}_FACES {len(faces)}")
        lines.append(f"CS_HOT float cs{cap}Vertex[{3 * len(m.v)}] = {{")
        for p in m.v:
            lines.append(f"    {p[0]:.4f}f, {p[1]:.4f}f, {p[2]:.4f}f,")
        lines.append("};")
        lines.append(f"CS_HOT unsigned short cs{cap}Index[{3 * len(faces)}] = {{")
        for a, b, c, *_ in faces:
            lines.append(f"    {a}, {b}, {c},")
        lines.append("};")
        lines.append(f"CS_HOT float cs{cap}Plane[{4 * len(faces)}] = {{")
        for *_, n, d in faces:
            lines.append(f"    {n[0]:.5f}f, {n[1]:.5f}f, {n[2]:.5f}f, {d:.5f}f,")
        lines.append("};")
        lines.append(f"CS_HOT uint cs{cap}Colour[{len(faces)}] = {{")
        for _, _, _, colour, _, _ in faces:
            lines.append(f"    0x{colour_word(colour):06x}u,")
        lines.append("};")
        lines.append("")
    OUT.write_text("\n".join(lines))
    return totals


def open_edges(m):
    """Edges used by one triangle only and not covered by another such edge
    lying along them (a T-junction): holes you could see through."""
    from collections import Counter
    count = Counter()
    for a, b, c, _ in m.f:
        for e in ((a, b), (b, c), (c, a)):
            count[tuple(sorted(e))] += 1
    single = [e for e, n in count.items() if n == 1]

    def on(p, e):
        a, b = m.v[e[0]], m.v[e[1]]
        ab, ap = sub(b, a), sub(p, a)
        l2 = dot(ab, ab)
        t = dot(ap, ab) / l2 if l2 > 1e-12 else -1.0
        if t < -1e-6 or t > 1.0 + 1e-6:
            return False
        q = (a[0] + ab[0] * t, a[1] + ab[1] * t, a[2] + ab[2] * t)
        return dot(sub(p, q), sub(p, q)) < 1e-8
    holes = []
    for e in single:
        a, b = m.v[e[0]], m.v[e[1]]
        for f in (0.25, 0.5, 0.75):
            p = tuple(a[j] + (b[j] - a[j]) * f for j in range(3))
            if not any(o != e and on(p, o) for o in single):
                holes.append((a, b))
                break
    return holes


def asymmetries(m):
    """What of the body m is not mirror-symmetric about x = 0, exactly. A
    triangle beside the centre line needs a mirrored one of its colour. A
    triangle across it (bonnet, roof, caps: flat panels whose normal has no
    x) must lie in a panel of one plane and colour with a mirrored outline.
    Only the steering wheel (left-hand drive) is left out."""
    def flip(p):
        return (0.0 - p[0], p[1], p[2])

    bad, side, panels = [], set(), {}
    for (ia, ib, ic, colour), face in zip(m.f[:m.symmetric], m.faces()):
        pts = (m.v[ia], m.v[ib], m.v[ic])
        if min(p[0] for p in pts) < 0.0 < max(p[0] for p in pts):
            n, d = face[4], face[5]
            if abs(n[0]) > 1e-6:
                bad.append(("across, tilted sideways", pts))
            panels.setdefault((round(n[1], 3), round(n[2], 3), round(d, 3), colour), []).append(pts)
        else:
            side.add((frozenset(pts), colour))
    for pts, colour in side:
        if (frozenset(flip(p) for p in pts), colour) not in side:
            bad.append(("beside, no mirror", tuple(pts)))
    for key, tris in panels.items():
        edges = {}
        for a, b, c in tris:
            for e in ((a, b), (b, c), (c, a)):
                k = frozenset(e)
                edges[k] = edges.get(k, 0) + 1
        outline = {k for k, count in edges.items() if count == 1}
        if outline != {frozenset(flip(p) for p in k) for k in outline}:
            bad.append(("across, outline", key))
    return bad


def check_meshes(meshes):
    for m in meshes:
        if m.name.startswith("body"):
            bad = asymmetries(m)
            assert not bad, (m.name, len(bad), bad[:3])
    paint = colour_word(BODY)
    for m in meshes:
        for _, _, _, colour in m.f:
            # Only the paint may carry the paint colour word (cs_draw_mesh()
            # repaints exactly those faces).
            assert colour == BODY or colour_word(colour) != paint, (m.name, colour)
        if m.name == "bodyhigh":
            assert all(c != GLASS for *_, c in m.f), "HIGH keeps a glass face"
        if m.name != "bodylow":
            # Closed: no gap shows the inside of a panel or the far side
            # through the car (LOW's wheel notches are open pockets).
            holes = open_edges(m)
            assert not holes, (m.name, holes[:4])


def preview(body, wheel, path, eye=(5.0, 2.6, 5.5), target=(0.0, 0.0, 0.0), focal=330, size=(640, 400)):
    """A painter's-algorithm view from eye towards target, flat shaded."""
    from PIL import Image, ImageDraw
    img = Image.new("RGB", size, (120, 170, 220))
    draw = ImageDraw.Draw(img)
    light = norm((0.4, 0.8, 0.3))
    fwd = norm(sub(target, eye))
    right = norm(cross((0.0, 1.0, 0.0), fwd))
    up = cross(fwd, right)

    def view(p):
        d = sub(p, eye)
        return dot(d, right), dot(d, up), dot(d, fwd)

    polys = []
    placements = [(body, (0, 0, 0), 1.0)]
    for wx, wz in ((0.80, 1.125), (-0.80, 1.125), (0.80, -1.375), (-0.80, -1.375)):
        placements.append((wheel, (wx, -0.19, wz), 1.0 if wx > 0 else -1.0))
    for mesh, (ox, oy, oz), sx in placements:
        for a, b, c, colour, n, d in mesh.faces():
            pts = []
            for i in (a, b, c):
                x, y, z = mesh.v[i]
                pts.append((x * sx + ox, y + oy, z * sx + oz))
            nn = (n[0] * sx, n[1], n[2] * sx)
            if dot(nn, sub(eye, pts[0])) <= 0:
                continue
            vs = [view(p) for p in pts]
            if min(v[2] for v in vs) <= 0.05:
                continue
            shade = 0.46 + 0.66 * max(0.0, dot(nn, light))
            rgb = tuple(min(255, int(c * shade * 255)) for c in colour)
            scr = [(size[0] / 2 + focal * v[0] / v[2], size[1] / 2 - focal * v[1] / v[2]) for v in vs]
            polys.append((max(v[2] for v in vs) * 0.5 + sum(v[2] for v in vs) / 6, scr, rgb))
    for _, scr, rgb in sorted(polys, key=lambda p: -p[0]):
        draw.polygon(scr, fill=rgb)
    img.save(path)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--preview", type=Path, help="base image path; one sheet per level is written next to it")
    args = parser.parse_args()
    meshes = [body_mesh("low"), body_mesh("mid"), body_mesh("high"),
              wheel_mesh(), wheel_mid_mesh(), wheel_high_mesh()]
    check_meshes(meshes)
    by_name = {m.name: m for m in meshes}
    assert len(by_name["bodylow"].f) <= 110, len(by_name["bodylow"].f)
    assert len(by_name["bodymid"].f) == 296, len(by_name["bodymid"].f)   # 238 + closed spoiler, mirrors, plate
    totals = emit(meshes)
    for m in meshes:
        print(f"{m.name}: {len(m.v)} vertices, {len(m.f)} triangles")
    for level, _, _ in LEVELS:
        print(f"{level}: {totals[level]} triangles (body + 4 wheels)")
    print(f"-> {OUT}")
    if args.preview:
        from PIL import Image
        views = [((5.0, 2.6, 5.5), (0, 0, 0), 330), ((-4.0, 1.8, -6.0), (0, 0, 0), 330),
                 ((2.4, 1.5, 2.0), (0.0, -0.05, 0.0), 300), ((3.2, 0.25, 0.4), (0.0, 0.0, -0.2), 330)]
        for level, body, wheel in LEVELS:
            sheet = Image.new("RGB", (1280, 800))
            for k, (eye, target, focal) in enumerate(views):
                tmp = args.preview.with_name(f"{args.preview.stem}_{level.lower()}_{k}.png")
                preview(by_name[body], by_name[wheel], tmp, eye, target, focal)
                sheet.paste(Image.open(tmp), ((k % 2) * 640, (k // 2) * 400))
            sheet.save(args.preview.with_name(f"{args.preview.stem}_{level.lower()}{args.preview.suffix}"))


if __name__ == "__main__":
    main()
