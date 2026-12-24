// collision_build.cpp - convex hulls, convex decomposition and mesh grids,
// computed in the editor (on the PC) and written into the generated game.

#include "collision_build.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <map>
#include <set>

#include "editor.h"

namespace {

struct V3 {
    double x = 0, y = 0, z = 0;
};
V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
V3 operator*(V3 a, double s) { return { a.x * s, a.y * s, a.z * s }; }
double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
double len(V3 a) { return std::sqrt(dot(a, a)); }

// ---- Incremental convex hull ------------------------------------------------------

struct Face {
    int a, b, c;
    V3 n;
    double d;
    bool alive;
};

Face make_face(const std::vector<V3> &p, int a, int b, int c) {
    Face f{ a, b, c, {}, 0.0, true };
    f.n = cross(p[b] - p[a], p[c] - p[a]);
    double l = len(f.n);
    if (l > 0) f.n = f.n * (1.0 / l);
    f.d = dot(f.n, p[a]);
    return f;
}

// Triangles (outward) of the hull of p, or false when p is flat or too small.
bool hull_faces(const std::vector<V3> &p, std::vector<Face> &faces) {
    faces.clear();
    int n = (int)p.size();
    if (n < 4) return false;
    double scale = 0;
    for (auto &q : p) scale = std::max({ scale, std::fabs(q.x), std::fabs(q.y), std::fabs(q.z) });
    double eps = 1e-9 * std::max(scale, 1e-6);
    // An initial tetrahedron from extreme points.
    int i0 = 0;
    for (int i = 1; i < n; ++i) if (p[i].x < p[i0].x) i0 = i;
    int i1 = -1;
    double best = 0;
    for (int i = 0; i < n; ++i) { double d = len(p[i] - p[i0]); if (d > best) { best = d; i1 = i; } }
    if (i1 < 0 || best < eps * 100) return false;
    V3 dir = (p[i1] - p[i0]) * (1.0 / best);
    int i2 = -1;
    best = 0;
    for (int i = 0; i < n; ++i) {
        V3 r = p[i] - p[i0];
        double d = len(r - dir * dot(r, dir));
        if (d > best) { best = d; i2 = i; }
    }
    if (i2 < 0 || best < eps * 100) return false;
    V3 nrm = cross(p[i1] - p[i0], p[i2] - p[i0]);
    nrm = nrm * (1.0 / len(nrm));
    int i3 = -1;
    best = 0;
    for (int i = 0; i < n; ++i) { double d = std::fabs(dot(p[i] - p[i0], nrm)); if (d > best) { best = d; i3 = i; } }
    if (i3 < 0 || best < eps * 100) return false;
    V3 inside = (p[i0] + p[i1] + p[i2] + p[i3]) * 0.25;
    int tet[4][3] = { { i0, i1, i2 }, { i0, i2, i3 }, { i0, i3, i1 }, { i1, i3, i2 } };
    for (auto &t : tet) {
        Face f = make_face(p, t[0], t[1], t[2]);
        if (dot(f.n, inside) - f.d > 0) f = make_face(p, t[0], t[2], t[1]);
        faces.push_back(f);
    }
    std::vector<char> used(n, 0);
    used[i0] = used[i1] = used[i2] = used[i3] = 1;
    for (int pi = 0; pi < n; ++pi) {
        if (used[pi]) continue;
        std::vector<int> visible;
        for (int f = 0; f < (int)faces.size(); ++f)
            if (faces[f].alive && dot(faces[f].n, p[pi]) - faces[f].d > eps) visible.push_back(f);
        if (visible.empty()) continue;
        std::set<std::pair<int, int>> edges;
        for (int f : visible) {
            int v[3] = { faces[f].a, faces[f].b, faces[f].c };
            for (int k = 0; k < 3; ++k) edges.insert({ v[k], v[(k + 1) % 3] });
        }
        for (int f : visible) faces[f].alive = false;
        for (auto &e : edges)
            if (!edges.count({ e.second, e.first })) faces.push_back(make_face(p, e.first, e.second, pi));
        // Drop dead faces now and then.
        if (faces.size() > 4096) {
            faces.erase(std::remove_if(faces.begin(), faces.end(), [](const Face &f) { return !f.alive; }), faces.end());
        }
    }
    faces.erase(std::remove_if(faces.begin(), faces.end(), [](const Face &f) { return !f.alive; }), faces.end());
    return faces.size() >= 4;
}

// Fills a Hull from faces over points p.
void faces_to_hull(const std::vector<V3> &p, const std::vector<Face> &faces, Hull &out) {
    out = Hull();
    std::map<int, int> remap;
    auto index = [&](int i) {
        auto it = remap.find(i);
        if (it != remap.end()) return it->second;
        int k = (int)remap.size();
        remap[i] = k;
        out.verts.insert(out.verts.end(), { (float)p[i].x, (float)p[i].y, (float)p[i].z });
        return k;
    };
    double volume = 0;
    for (auto &f : faces) {
        index(f.a); index(f.b); index(f.c);
        volume += dot(p[f.a], cross(p[f.b], p[f.c])) / 6.0;
        // Planes, merging coplanar faces.
        bool seen = false;
        for (size_t i = 0; i < out.planes.size(); i += 4) {
            V3 m{ out.planes[i], out.planes[i + 1], out.planes[i + 2] };
            if (dot(m, f.n) > 0.99999 && std::fabs(out.planes[i + 3] - f.d) < 1e-5 * (1.0 + std::fabs(f.d))) { seen = true; break; }
        }
        if (!seen) out.planes.insert(out.planes.end(), { (float)f.n.x, (float)f.n.y, (float)f.n.z, (float)f.d });
    }
    out.volume = (float)std::fabs(volume);
    // Edges between faces that are not coplanar.
    std::map<std::pair<int, int>, V3> firstNormal;
    std::set<std::pair<int, int>> drawn;
    for (auto &f : faces) {
        int v[3] = { f.a, f.b, f.c };
        for (int k = 0; k < 3; ++k) {
            int a = v[k], b = v[(k + 1) % 3];
            auto key = std::make_pair(std::min(a, b), std::max(a, b));
            auto it = firstNormal.find(key);
            if (it == firstNormal.end()) { firstNormal[key] = f.n; continue; }
            if (dot(it->second, f.n) < 0.9999 && drawn.insert(key).second) {
                out.edges.push_back(remap[key.first]);
                out.edges.push_back(remap[key.second]);
            }
        }
    }
}

// Evenly spread unit directions (a Fibonacci sphere).
std::vector<V3> directions(int count) {
    std::vector<V3> dirs;
    const double golden = 3.14159265358979 * (3.0 - std::sqrt(5.0));
    for (int i = 0; i < count; ++i) {
        double y = 1.0 - 2.0 * (i + 0.5) / count, r = std::sqrt(std::max(0.0, 1.0 - y * y)), a = golden * i;
        dirs.push_back({ std::cos(a) * r, y, std::sin(a) * r });
    }
    return dirs;
}

}  // namespace

bool build_hull(const std::vector<float> &points, int max_verts, Hull &out) {
    std::vector<V3> p;
    for (size_t i = 0; i + 2 < points.size(); i += 3) p.push_back({ points[i], points[i + 1], points[i + 2] });
    if (p.size() < 4) return false;
    // Flat sets: give them a thin thickness along their thinnest axis.
    V3 lo = p[0], hi = p[0];
    for (auto &q : p) {
        lo = { std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z) };
        hi = { std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z) };
    }
    V3 ext = hi - lo;
    double longest = std::max({ ext.x, ext.y, ext.z, 1e-6 });
    double thin = longest * 0.01;
    std::vector<Face> faces;
    if (!hull_faces(p, faces)) {
        size_t n = p.size();
        V3 off{ 0, 0, 0 };
        if (ext.x <= ext.y && ext.x <= ext.z) off.x = thin; else if (ext.y <= ext.z) off.y = thin; else off.z = thin;
        for (size_t i = 0; i < n; ++i) p.push_back(p[i] + off);
        if (!hull_faces(p, faces)) return false;
    }
    // Simplify: keep the points extreme along evenly spread directions.
    std::set<int> hullPoints;
    for (auto &f : faces) { hullPoints.insert(f.a); hullPoints.insert(f.b); hullPoints.insert(f.c); }
    std::vector<V3> hp;
    for (int i : hullPoints) hp.push_back(p[i]);
    if ((int)hp.size() > max_verts) {
        for (int count = max_verts * 2; count >= 4; count = count * 3 / 4) {
            std::set<int> chosen;
            for (auto &d : directions(count)) {
                int bestI = 0;
                double bestD = -1e300;
                for (int i = 0; i < (int)hp.size(); ++i) { double v = dot(hp[i], d); if (v > bestD) { bestD = v; bestI = i; } }
                chosen.insert(bestI);
            }
            std::vector<V3> sub;
            for (int i : chosen) sub.push_back(hp[i]);
            std::vector<Face> subFaces;
            if ((int)sub.size() <= max_verts && hull_faces(sub, subFaces)) {
                faces_to_hull(sub, subFaces, out);
                if (out.vertex_count() <= max_verts) return true;
            }
        }
    }
    std::vector<Face> hullFaces;
    if (!hull_faces(hp, hullFaces)) return false;
    faces_to_hull(hp, hullFaces, out);
    return true;
}

// ---- Convex decomposition ----------------------------------------------------------

namespace {

struct Voxels {
    int nx = 0, ny = 0, nz = 0;
    double size = 1;
    V3 origin;
    std::vector<uint8_t> solid;   // 1 = inside or on the surface
    int index(int x, int y, int z) const { return (z * ny + y) * nx + x; }
    V3 center(int i) const {
        int x = i % nx, y = (i / nx) % ny, z = i / (nx * ny);
        return { origin.x + (x + 0.5) * size, origin.y + (y + 0.5) * size, origin.z + (z + 0.5) * size };
    }
};

// Surface voxels (sampled triangles), then everything not reachable from
// outside: the solid interior of a closed mesh.
bool voxelize(const MeshAsset &m, int resolution, Voxels &v) {
    if (m.positions.empty()) return false;
    V3 lo{ m.bmin[0], m.bmin[1], m.bmin[2] }, hi{ m.bmax[0], m.bmax[1], m.bmax[2] };
    V3 ext = hi - lo;
    double longest = std::max({ ext.x, ext.y, ext.z, 1e-6 });
    v.size = longest / std::max(resolution, 4);
    v.origin = lo - V3{ v.size, v.size, v.size };
    v.nx = (int)std::ceil(ext.x / v.size) + 2;
    v.ny = (int)std::ceil(ext.y / v.size) + 2;
    v.nz = (int)std::ceil(ext.z / v.size) + 2;
    v.solid.assign((size_t)v.nx * v.ny * v.nz, 0);
    auto mark = [&](V3 q) {
        int x = (int)((q.x - v.origin.x) / v.size), y = (int)((q.y - v.origin.y) / v.size), z = (int)((q.z - v.origin.z) / v.size);
        if (x >= 0 && y >= 0 && z >= 0 && x < v.nx && y < v.ny && z < v.nz) v.solid[v.index(x, y, z)] = 1;
    };
    const auto &P = m.positions;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        V3 a{ P[m.indices[t] * 3], P[m.indices[t] * 3 + 1], P[m.indices[t] * 3 + 2] };
        V3 b{ P[m.indices[t + 1] * 3], P[m.indices[t + 1] * 3 + 1], P[m.indices[t + 1] * 3 + 2] };
        V3 c{ P[m.indices[t + 2] * 3], P[m.indices[t + 2] * 3 + 1], P[m.indices[t + 2] * 3 + 2] };
        double edge = std::max({ len(b - a), len(c - a), len(c - b) });
        int n = std::max(1, (int)std::ceil(edge / (v.size * 0.4)));
        for (int i = 0; i <= n; ++i)
            for (int j = 0; j + i <= n; ++j) mark(a + (b - a) * ((double)i / n) + (c - a) * ((double)j / n));
    }
    // Flood the outside from a padding corner.
    std::vector<uint8_t> outside(v.solid.size(), 0);
    std::deque<int> queue;
    queue.push_back(0);
    outside[0] = 1;
    while (!queue.empty()) {
        int i = queue.front();
        queue.pop_front();
        int x = i % v.nx, y = (i / v.nx) % v.ny, z = i / (v.nx * v.ny);
        const int dx[6] = { 1, -1, 0, 0, 0, 0 }, dy[6] = { 0, 0, 1, -1, 0, 0 }, dz[6] = { 0, 0, 0, 0, 1, -1 };
        for (int k = 0; k < 6; ++k) {
            int X = x + dx[k], Y = y + dy[k], Z = z + dz[k];
            if (X < 0 || Y < 0 || Z < 0 || X >= v.nx || Y >= v.ny || Z >= v.nz) continue;
            int j = v.index(X, Y, Z);
            if (outside[j] || v.solid[j]) continue;
            outside[j] = 1;
            queue.push_back(j);
        }
    }
    for (size_t i = 0; i < v.solid.size(); ++i) if (!outside[i]) v.solid[i] = 1;
    return true;
}

struct Part {
    std::vector<int> voxels;      // Indices into Voxels
    double volume = 0;            // Voxel volume
    double hull_volume = 0;
    double concavity = 0;         // (hull - voxels) / mesh volume
};

// Points whose hull is the hull of a voxel set: the corners of its voxels
// that are extreme along `count` directions (support points).
std::vector<V3> support_points(const Voxels &v, const std::vector<int> &voxels, const std::vector<V3> &dirs) {
    std::vector<V3> pts;
    double h = v.size * 0.5;
    for (auto &d : dirs) {
        V3 corner{ d.x >= 0 ? h : -h, d.y >= 0 ? h : -h, d.z >= 0 ? h : -h };
        double best = -1e300;
        V3 bestP;
        for (int i : voxels) {
            V3 c = v.center(i);
            double s = dot(c, d);
            if (s > best) { best = s; bestP = c; }
        }
        pts.push_back(bestP + corner);
    }
    return pts;
}

double hull_volume_of(const std::vector<V3> &pts) {
    std::vector<Face> faces;
    if (!hull_faces(pts, faces)) return 0;
    double volume = 0;
    for (auto &f : faces) volume += dot(pts[f.a], cross(pts[f.b], pts[f.c])) / 6.0;
    return std::fabs(volume);
}

// Only boundary voxels can be support points: those with a neighbor outside the set.
std::vector<int> boundary(const Voxels &v, const std::vector<int> &voxels, const std::vector<uint8_t> &member) {
    std::vector<int> out;
    for (int i : voxels) {
        int x = i % v.nx, y = (i / v.nx) % v.ny, z = i / (v.nx * v.ny);
        bool edge = x == 0 || y == 0 || z == 0 || x == v.nx - 1 || y == v.ny - 1 || z == v.nz - 1 ||
                    !member[v.index(x + 1, y, z)] || !member[v.index(x - 1, y, z)] || !member[v.index(x, y + 1, z)] ||
                    !member[v.index(x, y - 1, z)] || !member[v.index(x, y, z + 1)] || !member[v.index(x, y, z - 1)];
        if (edge) out.push_back(i);
    }
    return out;
}

void measure(const Voxels &v, Part &p, double meshVolume, const std::vector<V3> &dirs, std::vector<uint8_t> &member) {
    for (int i : p.voxels) member[i] = 1;
    std::vector<int> edge = boundary(v, p.voxels, member);
    for (int i : p.voxels) member[i] = 0;
    p.volume = p.voxels.size() * v.size * v.size * v.size;
    p.hull_volume = hull_volume_of(support_points(v, edge.empty() ? p.voxels : edge, dirs));
    p.concavity = std::max(0.0, p.hull_volume - p.volume) / std::max(meshVolume, 1e-12);
}

}  // namespace

const DecomposeResult &decompose(const MeshAsset &mesh, const DecomposeParams &params) {
    static std::map<std::string, DecomposeResult> cache;
    char key[256];
    snprintf(key, sizeof key, "%s|%zu|%zu|%g|%g|%d|%d|%d|%g", mesh.name.c_str(), mesh.positions.size(), mesh.indices.size(),
             mesh.bmax[0] - mesh.bmin[0], mesh.bmax[1] - mesh.bmin[1], params.resolution, params.max_pieces,
             params.max_verts, params.concavity);
    auto found = cache.find(key);
    if (found != cache.end()) return found->second;
    DecomposeResult &result = cache[key];
    auto start = std::chrono::steady_clock::now();

    Voxels v;
    if (!voxelize(mesh, params.resolution, v)) { result.note = "empty mesh"; return result; }
    std::vector<int> all;
    for (int i = 0; i < (int)v.solid.size(); ++i) if (v.solid[i]) all.push_back(i);
    result.voxels = (int)all.size();
    double meshVolume = all.size() * v.size * v.size * v.size;
    result.mesh_volume = (float)meshVolume;
    std::vector<uint8_t> member(v.solid.size(), 0);
    const std::vector<V3> dirs = directions(48);

    std::vector<Part> parts(1);
    parts[0].voxels = all;
    measure(v, parts[0], meshVolume, dirs, member);
    // Split the most concave piece until each is convex enough or the budget is spent.
    while ((int)parts.size() < params.max_pieces) {
        int worst = -1;
        for (int i = 0; i < (int)parts.size(); ++i)
            if (parts[i].concavity > params.concavity && parts[i].voxels.size() >= 8 &&
                (worst < 0 || parts[i].concavity > parts[worst].concavity)) worst = i;
        if (worst < 0) break;
        Part &p = parts[worst];
        // Candidate planes: 9 per axis across the piece; keep the split whose
        // two halves are the least concave together.
        int lo[3] = { 1 << 30, 1 << 30, 1 << 30 }, hi[3] = { -1, -1, -1 };
        for (int i : p.voxels) {
            int c[3] = { i % v.nx, (i / v.nx) % v.ny, i / (v.nx * v.ny) };
            for (int k = 0; k < 3; ++k) { if (c[k] < lo[k]) lo[k] = c[k]; if (c[k] > hi[k]) hi[k] = c[k]; }
        }
        double bestCost = 1e300;
        Part bestA, bestB;
        for (int axis = 0; axis < 3; ++axis) {
            int span = hi[axis] - lo[axis];
            if (span < 1) continue;
            for (int s = 1; s <= 9; ++s) {
                int plane = lo[axis] + (int)std::lround(span * s / 10.0);
                if (plane <= lo[axis] || plane > hi[axis]) continue;
                Part a, b;
                for (int i : p.voxels) {
                    int c = axis == 0 ? i % v.nx : (axis == 1 ? (i / v.nx) % v.ny : i / (v.nx * v.ny));
                    (c < plane ? a : b).voxels.push_back(i);
                }
                if (a.voxels.empty() || b.voxels.empty()) continue;
                measure(v, a, meshVolume, dirs, member);
                measure(v, b, meshVolume, dirs, member);
                double cost = a.concavity + b.concavity;
                if (cost < bestCost) { bestCost = cost; bestA = std::move(a); bestB = std::move(b); }
            }
        }
        if (bestCost >= 1e300 || bestCost >= p.concavity) {
            p.concavity = 0;   // No split helps: keep it as it is
            continue;
        }
        parts[worst] = std::move(bestA);
        parts.push_back(std::move(bestB));
    }

    // Each piece: the hull of its voxels, simplified to the vertex budget and
    // clamped to the mesh's bounds.
    const std::vector<V3> fine = directions(256);
    for (auto &p : parts) {
        for (int i : p.voxels) member[i] = 1;
        std::vector<int> edge = boundary(v, p.voxels, member);
        for (int i : p.voxels) member[i] = 0;
        std::vector<V3> pts = support_points(v, edge.empty() ? p.voxels : edge, fine);
        std::vector<float> flat;
        for (auto &q : pts) {
            flat.push_back((float)std::clamp(q.x, (double)mesh.bmin[0], (double)mesh.bmax[0]));
            flat.push_back((float)std::clamp(q.y, (double)mesh.bmin[1], (double)mesh.bmax[1]));
            flat.push_back((float)std::clamp(q.z, (double)mesh.bmin[2], (double)mesh.bmax[2]));
        }
        Hull h;
        bool built = build_hull(flat, params.max_verts, h);
        if (built) {
            result.hull_volume += h.volume;
            result.pieces.push_back(std::move(h));
        }
    }
    // An open mesh floods its inside too, leaving only a shell of voxels.
    if (meshVolume > 0 && result.hull_volume > 0 && parts.size() == 1 && parts[0].concavity > 0.5)
        result.note = "the mesh may not be closed: its surface was decomposed";
    result.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return result;
}

const Hull &mesh_hull(const MeshAsset &mesh, int max_verts) {
    static std::map<std::string, Hull> cache;
    char key[200];
    snprintf(key, sizeof key, "%s|%zu|%zu|%g|%d", mesh.name.c_str(), mesh.positions.size(), mesh.indices.size(),
             mesh.bmax[0] - mesh.bmin[0], max_verts);
    auto found = cache.find(key);
    if (found != cache.end()) return found->second;
    Hull &h = cache[key];
    build_hull(mesh.positions, max_verts, h);
    return h;
}

// ---- Triangle mesh grids ---------------------------------------------------------------

void build_grid(const std::vector<float> &verts, const std::vector<uint16_t> &tris, GridMesh &out) {
    out = GridMesh();
    out.verts = verts;
    out.tris = tris;
    if (verts.empty()) return;
    // Accumulate in locals (see mesh_bounds in project.cpp: MSVC /O2 miscompiled
    // the in-place std::min/std::max form).
    float lo[3] = { verts[0], verts[1], verts[2] }, hi[3] = { verts[0], verts[1], verts[2] };
    for (size_t i = 0; i + 2 < verts.size(); i += 3)
        for (int k = 0; k < 3; ++k) {
            float v = verts[i + k];
            if (v < lo[k]) lo[k] = v;
            if (v > hi[k]) hi[k] = v;
        }
    for (int k = 0; k < 3; ++k) { out.bmin[k] = lo[k]; out.bmax[k] = hi[k]; }
    float longest = std::max({ out.bmax[0] - out.bmin[0], out.bmax[1] - out.bmin[1], out.bmax[2] - out.bmin[2], 1e-3f });
    int triangles = (int)tris.size() / 3;
    // About two triangles per cell along the surface; at most 32 cells per axis.
    int perAxis = std::clamp((int)std::lround(std::sqrt(triangles / 2.0)), 1, 32);
    out.cell = longest / perAxis;
    auto cells = [&](int k) { return 1 + (int)((out.bmax[k] - out.bmin[k]) / out.cell); };
    out.nx = cells(0); out.ny = cells(1); out.nz = cells(2);
    auto cellIndex = [&](float v, int k) {
        int n = k == 0 ? out.nx : (k == 1 ? out.ny : out.nz);
        int i = (int)((v - out.bmin[k]) / out.cell);
        return std::clamp(i, 0, n - 1);
    };
    std::vector<std::vector<uint16_t>> lists((size_t)out.nx * out.ny * out.nz);
    for (int t = 0; t < triangles; ++t) {
        float lo[3], hi[3];
        for (int k = 0; k < 3; ++k) { lo[k] = 1e30f; hi[k] = -1e30f; }
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) {
                float v = verts[tris[t * 3 + j] * 3 + k];
                if (v < lo[k]) lo[k] = v;
                if (v > hi[k]) hi[k] = v;
            }
        for (int z = cellIndex(lo[2], 2); z <= cellIndex(hi[2], 2); ++z)
            for (int y = cellIndex(lo[1], 1); y <= cellIndex(hi[1], 1); ++y)
                for (int x = cellIndex(lo[0], 0); x <= cellIndex(hi[0], 0); ++x)
                    lists[((size_t)z * out.ny + y) * out.nx + x].push_back((uint16_t)t);
    }
    out.starts.push_back(0);
    for (auto &l : lists) {
        out.list.insert(out.list.end(), l.begin(), l.end());
        out.starts.push_back((uint32_t)out.list.size());
    }
}
