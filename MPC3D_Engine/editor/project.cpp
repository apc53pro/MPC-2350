// project.cpp - MPC3D projects: the .mpc3d text format, built-in and
// imported assets (images through Windows Imaging Component, Wavefront OBJ
// meshes) and script files.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <tuple>

#include "editor.h"

// ---- Names and paths --------------------------------------------------------

std::string make_identifier(const std::string &text) {
    std::string out;
    for (char c : text) {
        unsigned char u = (unsigned char)c;
        if (isalnum(u) || c == '_') out += c;
        else if (c == ' ' || c == '-' || c == '.') out += '_';
    }
    if (out.empty()) out = "item";
    if (isdigit((unsigned char)out[0])) out = "n" + out;
    return out;
}

std::string unique_object_name(const Project &p, const std::string &base) {
    std::string root = make_identifier(base);
    if (p.find_object(root) < 0) return root;
    for (int i = 2;; ++i) {
        std::string name = root + std::to_string(i);
        if (p.find_object(name) < 0) return name;
    }
}

std::string unique_asset_name(const Project &p, const std::string &base) {
    std::string root = make_identifier(base);
    auto taken = [&](const std::string &n) {
        for (auto &t : p.textures) if (t.name == n) return true;
        for (auto &m : p.meshes) if (m.name == n) return true;
        for (auto &t : p.terrains) if (t.name == n) return true;
        return false;
    };
    if (!taken(root)) return root;
    for (int i = 2;; ++i) {
        std::string name = root + std::to_string(i);
        if (!taken(name)) return name;
    }
}

TextureAsset *Project::find_texture(const std::string &n) {
    for (auto &t : textures) if (t.name == n) return &t;
    return nullptr;
}

MeshAsset *Project::find_mesh(const std::string &n) {
    for (auto &m : meshes) if (m.name == n) return &m;
    return nullptr;
}

TerrainAsset *Project::find_terrain(const std::string &n) {
    for (auto &t : terrains) if (t.name == n) return &t;
    return nullptr;
}

int Project::find_object(const std::string &n) const {
    for (size_t i = 0; i < objects.size(); ++i) if (objects[i].name == n) return (int)i;
    return -1;
}

static std::string dir_of(const std::string &path) {
    size_t slash = path.find_last_of("\\/");
    return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

static std::string stem_of(const std::string &path) {
    size_t slash = path.find_last_of("\\/");
    std::string file = slash == std::string::npos ? path : path.substr(slash + 1);
    size_t dot = file.find_last_of('.');
    return dot == std::string::npos ? file : file.substr(0, dot);
}

static bool is_absolute(const std::string &p) {
    return (p.size() > 1 && p[1] == ':') || (!p.empty() && (p[0] == '\\' || p[0] == '/'));
}

static std::string join_path(const std::string &dir, const std::string &rel) {
    if (is_absolute(rel)) return rel;
    return dir + "\\" + rel;
}

std::string relative_path(const std::string &from_dir, const std::string &path) {
    std::string a = from_dir, b = path;
    std::transform(a.begin(), a.end(), a.begin(), ::tolower);
    std::transform(b.begin(), b.end(), b.begin(), ::tolower);
    std::replace(a.begin(), a.end(), '/', '\\');
    std::replace(b.begin(), b.end(), '/', '\\');
    if (b.size() > a.size() + 1 && b.compare(0, a.size(), a) == 0 && b[a.size()] == '\\')
        return path.substr(a.size() + 1);
    return path;
}

// ---- Built-in textures --------------------------------------------------------

static uint16_t rgb565(int r, int g, int b) {
    r = std::clamp(r, 0, 255); g = std::clamp(g, 0, 255); b = std::clamp(b, 0, 255);
    return (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}

std::vector<std::string> builtin_textures() { return { "checker", "crate", "brick", "grid", "white" }; }

static bool builtin_texture(TextureAsset &t, const std::string &kind) {
    auto make = [&](int w, int h) { t.width = w; t.height = h; t.pixels.assign((size_t)w * h, 0); };
    if (kind == "checker") {
        make(32, 32);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                t.pixels[y * 32 + x] = ((x >> 4) ^ (y >> 4)) & 1 ? rgb565(0x48, 0x6e, 0x5a) : rgb565(0x30, 0x4a, 0x3c);
    } else if (kind == "crate") {
        make(64, 64);
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                int grain = ((x * 7 + y * 3) ^ (y * 11)) & 15;
                int r = 150 + grain * 3, g = 100 + grain * 2, b = 50 + grain;
                if (((y >> 3) & 1) == 0 && (x & 7) == 0) { r -= 40; g -= 30; b -= 15; }
                bool frame = x < 6 || x >= 58 || y < 6 || y >= 58;
                int dx = x - y;
                if (frame || (dx >= -4 && dx <= 4)) { r = 95 + grain; g = 60 + grain; b = 28; }
                if (x == 0 || y == 0 || x == 63 || y == 63) { r = 40; g = 26; b = 12; }
                t.pixels[y * 64 + x] = rgb565(r, g, b);
            }
        }
    } else if (kind == "brick") {
        make(64, 64);
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                int row = y / 16, offset = (row & 1) ? 16 : 0;
                bool mortar = (y % 16) < 2 || ((x + offset) % 32) < 2;
                int n = ((x * 13 + y * 7) ^ (x * y)) & 15;
                t.pixels[y * 64 + x] = mortar ? rgb565(170 + n, 165 + n, 150 + n)
                                              : rgb565(150 + n * 3 + row * 4, 60 + n, 45 + n);
            }
        }
    } else if (kind == "grid") {
        make(32, 32);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                t.pixels[y * 32 + x] = (x == 0 || y == 0) ? rgb565(0x90, 0xd0, 0xff) : rgb565(0x20, 0x26, 0x34);
    } else if (kind == "white") {
        make(8, 8);
        std::fill(t.pixels.begin(), t.pixels.end(), (uint16_t)0xffff);
    } else {
        return false;
    }
    t.keyed = false;
    return true;
}

// ---- Image files (Windows Imaging Component) ------------------------------------

static bool load_image_file(TextureAsset &t, const std::string &path) {
    IWICImagingFactory *factory = nullptr;
    IWICBitmapDecoder *decoder = nullptr;
    IWICBitmapFrameDecode *frame = nullptr;
    IWICFormatConverter *converter = nullptr;
    bool ok = false;
    std::wstring wpath(MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, nullptr, 0), L'\0');
    MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, &wpath[0], (int)wpath.size());
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
        t.error = "Windows Imaging Component is unavailable";
    } else if (FAILED(factory->CreateDecoderFromFilename(wpath.c_str(), nullptr, GENERIC_READ,
                                                        WICDecodeMetadataCacheOnDemand, &decoder))) {
        t.error = "cannot open or decode " + path;
    } else if (FAILED(decoder->GetFrame(0, &frame)) || FAILED(factory->CreateFormatConverter(&converter)) ||
               FAILED(converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                            nullptr, 0.0, WICBitmapPaletteTypeCustom)) ||
               FAILED(converter->GetSize(&w, &h))) {
        t.error = "cannot convert " + path;
    } else if (w < 1 || h < 1 || w > (UINT)kMaxTextureSide || h > (UINT)kMaxTextureSide) {
        t.error = "image is " + std::to_string(w) + "x" + std::to_string(h) +
                  "; the GPU takes 1..1024 on each side";
    } else {
        std::vector<uint8_t> rgba((size_t)w * h * 4);
        if (SUCCEEDED(converter->CopyPixels(nullptr, w * 4, (UINT)rgba.size(), rgba.data()))) {
            t.width = (int)w;
            t.height = (int)h;
            t.pixels.resize((size_t)w * h);
            t.keyed = false;
            for (size_t i = 0; i < t.pixels.size(); ++i) {
                const uint8_t *p = &rgba[i * 4];
                uint16_t c = rgb565(p[0], p[1], p[2]);
                if (p[3] < 128) { c = kKey565; t.keyed = true; }
                else if (c == kKey565) c = kKey565 - 1;   // Keep opaque magenta opaque.
                t.pixels[i] = c;
            }
            ok = true;
        } else {
            t.error = "cannot read pixels of " + path;
        }
    }
    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    return ok;
}

bool texture_load(TextureAsset &t, const std::string &project_dir) {
    t.error.clear();
    if (t.source.rfind("builtin:", 0) == 0) {
        if (builtin_texture(t, t.source.substr(8))) return true;
        t.error = "unknown built-in texture " + t.source;
        return false;
    }
    return load_image_file(t, join_path(project_dir, t.source));
}

// ---- Meshes -----------------------------------------------------------------

std::vector<std::string> builtin_meshes() {
    return { "cube", "plane", "sphere", "cylinder", "pyramid", "ramp", "stairs", "arch" };
}

// Accumulates in locals: MSVC 14.44 /O2 miscompiled the in-place form
// (m.bmin[a] = std::min(m.bmin[a], ...)), keeping only the first vertex.
static void mesh_bounds(MeshAsset &m) {
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    for (size_t i = 0; i + 2 < m.positions.size(); i += 3)
        for (int a = 0; a < 3; ++a) {
            float v = m.positions[i + a];
            if (v < lo[a]) lo[a] = v;
            if (v > hi[a]) hi[a] = v;
        }
    for (int a = 0; a < 3; ++a) {
        m.bmin[a] = m.positions.empty() ? 0.0f : lo[a];
        m.bmax[a] = m.positions.empty() ? 0.0f : hi[a];
    }
}

// The engine's front faces have (b-a) x (c-a) pointing outward. Built-in
// shapes are convex around `center` (or face `up` for the plane): orient
// every triangle that way.
static void orient_outward(MeshAsset &m, const float *center, const float *up) {
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const float *a = &m.positions[m.indices[t] * 3];
        const float *b = &m.positions[m.indices[t + 1] * 3];
        const float *c = &m.positions[m.indices[t + 2] * 3];
        float e[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
        float f[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        float n[3] = { e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0] };
        float out[3];
        if (up) { out[0] = up[0]; out[1] = up[1]; out[2] = up[2]; }
        else for (int i = 0; i < 3; ++i) out[i] = (a[i] + b[i] + c[i]) / 3.0f - center[i];
        if (n[0] * out[0] + n[1] * out[1] + n[2] * out[2] < 0) std::swap(m.indices[t + 1], m.indices[t + 2]);
    }
}

static void add_vertex(MeshAsset &m, float x, float y, float z, float u, float v) {
    m.positions.insert(m.positions.end(), { x, y, z });
    m.uvs.insert(m.uvs.end(), { u, v });
}

static void add_triangle(MeshAsset &m, int a, int b, int c) {
    m.indices.insert(m.indices.end(), { (uint16_t)a, (uint16_t)b, (uint16_t)c });
}

// Orients the triangles from index `first` on outward from `center` (one convex part).
static void orient_from(MeshAsset &m, size_t first, const float *center) {
    MeshAsset part;
    part.positions = m.positions;
    part.indices.assign(m.indices.begin() + first, m.indices.end());
    orient_outward(part, center, nullptr);
    std::copy(part.indices.begin(), part.indices.end(), m.indices.begin() + first);
}

// An axis-aligned box as six quads, each mapping the whole texture.
static void add_box(MeshAsset &m, float x0, float x1, float y0, float y1, float z0, float z1) {
    size_t first = m.indices.size();
    const float lo[3] = { x0, y0, z0 }, hi[3] = { x1, y1, z1 };
    for (int axis = 0; axis < 3; ++axis) {
        for (int side = 0; side < 2; ++side) {
            int u = (axis + 1) % 3, v = (axis + 2) % 3;
            int base = m.vertex_count();
            for (int c = 0; c < 4; ++c) {
                float p[3];
                p[axis] = side ? hi[axis] : lo[axis];
                p[u] = (c == 1 || c == 2) ? hi[u] : lo[u];
                p[v] = c >= 2 ? hi[v] : lo[v];
                add_vertex(m, p[0], p[1], p[2], (c == 1 || c == 2) ? 1.0f : 0.0f, c >= 2 ? 1.0f : 0.0f);
            }
            add_triangle(m, base, base + 1, base + 2);
            add_triangle(m, base, base + 2, base + 3);
        }
    }
    const float center[3] = { 0.5f * (x0 + x1), 0.5f * (y0 + y1), 0.5f * (z0 + z1) };
    orient_from(m, first, center);
}

static bool builtin_mesh(MeshAsset &m, const std::string &kind) {
    m.positions.clear(); m.uvs.clear(); m.indices.clear();
    const float center[3] = { 0, 0, 0 };
    const float pi = 3.14159265f;
    if (kind == "cube") {
        // Outward normal n, tangents u, v per face (engine.tch's table).
        static const float faces[6][9] = {
            { 0, 0, -1, 1, 0, 0, 0, 1, 0 }, { 0, 0, 1, -1, 0, 0, 0, 1, 0 },
            { 1, 0, 0, 0, 0, 1, 0, 1, 0 },  { -1, 0, 0, 0, 0, -1, 0, 1, 0 },
            { 0, 1, 0, 1, 0, 0, 0, 0, 1 },  { 0, -1, 0, 1, 0, 0, 0, 0, -1 } };
        static const float cu[4] = { -1, 1, 1, -1 }, cv[4] = { 1, 1, -1, -1 };
        for (int f = 0; f < 6; ++f) {
            const float *F = faces[f];
            for (int c = 0; c < 4; ++c)
                add_vertex(m, 0.5f * (F[0] + F[3] * cu[c] + F[6] * cv[c]), 0.5f * (F[1] + F[4] * cu[c] + F[7] * cv[c]),
                           0.5f * (F[2] + F[5] * cu[c] + F[8] * cv[c]), (c == 1 || c == 2) ? 1.0f : 0.0f, c >= 2 ? 1.0f : 0.0f);
            add_triangle(m, f * 4, f * 4 + 1, f * 4 + 2);
            add_triangle(m, f * 4, f * 4 + 2, f * 4 + 3);
        }
        orient_outward(m, center, nullptr);
    } else if (kind == "plane") {
        const int cells = 8;
        for (int j = 0; j <= cells; ++j)
            for (int i = 0; i <= cells; ++i)
                add_vertex(m, -0.5f + (float)i / cells, 0.0f, -0.5f + (float)j / cells,
                           (float)i / cells, 1.0f - (float)j / cells);
        for (int j = 0; j < cells; ++j)
            for (int i = 0; i < cells; ++i) {
                int a = j * (cells + 1) + i, b = a + 1, c = a + cells + 1, d = c + 1;
                add_triangle(m, c, d, b);
                add_triangle(m, c, b, a);
            }
        const float up[3] = { 0, 1, 0 };
        orient_outward(m, center, up);
    } else if (kind == "sphere") {
        const int lon = 16, lat = 10;
        for (int i = 0; i <= lat; ++i) {
            float theta = pi * i / lat;
            for (int j = 0; j <= lon; ++j) {
                float phi = 2.0f * pi * j / lon;
                add_vertex(m, 0.5f * sinf(theta) * cosf(phi), 0.5f * cosf(theta), 0.5f * sinf(theta) * sinf(phi),
                           (float)j / lon, (float)i / lat);
            }
        }
        for (int i = 0; i < lat; ++i)
            for (int j = 0; j < lon; ++j) {
                int a = i * (lon + 1) + j, b = a + 1, c = a + lon + 1, d = c + 1;
                if (i != 0) add_triangle(m, a, b, c);
                if (i != lat - 1) add_triangle(m, b, d, c);
            }
        orient_outward(m, center, nullptr);
    } else if (kind == "cylinder") {
        const int seg = 16;
        for (int j = 0; j <= seg; ++j) {
            float phi = 2.0f * pi * j / seg;
            float x = 0.5f * cosf(phi), z = 0.5f * sinf(phi);
            add_vertex(m, x, 0.5f, z, (float)j / seg, 0.0f);
            add_vertex(m, x, -0.5f, z, (float)j / seg, 1.0f);
        }
        for (int j = 0; j < seg; ++j) {
            int a = j * 2, b = a + 1, c = a + 2, d = a + 3;
            add_triangle(m, a, c, b);
            add_triangle(m, c, d, b);
        }
        for (int cap = 0; cap < 2; ++cap) {
            float y = cap ? -0.5f : 0.5f;
            int centerIndex = m.vertex_count();
            add_vertex(m, 0.0f, y, 0.0f, 0.5f, 0.5f);
            for (int j = 0; j <= seg; ++j) {
                float phi = 2.0f * pi * j / seg;
                add_vertex(m, 0.5f * cosf(phi), y, 0.5f * sinf(phi), 0.5f + 0.5f * cosf(phi), 0.5f + 0.5f * sinf(phi));
            }
            for (int j = 0; j < seg; ++j) add_triangle(m, centerIndex, centerIndex + 1 + j, centerIndex + 2 + j);
        }
        orient_outward(m, center, nullptr);
    } else if (kind == "pyramid") {
        const float base[4][2] = { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f } };
        for (int s = 0; s < 4; ++s) {
            int i = m.vertex_count();
            const float *p = base[s], *q = base[(s + 1) % 4];
            add_vertex(m, p[0], -0.5f, p[1], 0.0f, 1.0f);
            add_vertex(m, q[0], -0.5f, q[1], 1.0f, 1.0f);
            add_vertex(m, 0.0f, 0.5f, 0.0f, 0.5f, 0.0f);
            add_triangle(m, i, i + 1, i + 2);
        }
        int b = m.vertex_count();
        for (int s = 0; s < 4; ++s) add_vertex(m, base[s][0], -0.5f, base[s][1], base[s][0] + 0.5f, base[s][1] + 0.5f);
        add_triangle(m, b, b + 1, b + 2);
        add_triangle(m, b, b + 2, b + 3);
        orient_outward(m, center, nullptr);
    } else if (kind == "ramp") {
        // A 45-degree wedge rising toward +x: base y = -0.5, top edge at x = +0.5.
        const float P[6][3] = { { -0.5f, -0.5f, -0.5f }, { 0.5f, -0.5f, -0.5f }, { 0.5f, 0.5f, -0.5f },
                                { -0.5f, -0.5f, 0.5f },  { 0.5f, -0.5f, 0.5f },  { 0.5f, 0.5f, 0.5f } };
        auto quad = [&](int a, int b, int c, int d) {
            int i = m.vertex_count();
            add_vertex(m, P[a][0], P[a][1], P[a][2], 0, 1); add_vertex(m, P[b][0], P[b][1], P[b][2], 1, 1);
            add_vertex(m, P[c][0], P[c][1], P[c][2], 1, 0); add_vertex(m, P[d][0], P[d][1], P[d][2], 0, 0);
            add_triangle(m, i, i + 1, i + 2); add_triangle(m, i, i + 2, i + 3);
        };
        auto tri = [&](int a, int b, int c) {
            int i = m.vertex_count();
            add_vertex(m, P[a][0], P[a][1], P[a][2], 0, 1); add_vertex(m, P[b][0], P[b][1], P[b][2], 1, 1);
            add_vertex(m, P[c][0], P[c][1], P[c][2], 1, 0);
            add_triangle(m, i, i + 1, i + 2);
        };
        quad(0, 1, 4, 3);   // Bottom
        quad(1, 2, 5, 4);   // Back (x = +0.5)
        quad(0, 3, 5, 2);   // Slope
        tri(0, 2, 1);       // Sides
        tri(3, 4, 5);
        const float centroid[3] = { 1.0f / 6.0f, -1.0f / 6.0f, 0.0f };
        orient_outward(m, centroid, nullptr);
    } else if (kind == "stairs") {
        // Four steps of 0.25 rising toward +z (overlapping boxes: concave).
        for (int i = 0; i < 4; ++i)
            add_box(m, -0.5f, 0.5f, -0.5f, -0.5f + 0.25f * (i + 1), -0.5f + 0.25f * i, 0.5f);
    } else if (kind == "arch") {
        // Two pillars and a beam: a concave arch with a tunnel along z.
        add_box(m, -0.5f, -0.25f, -0.5f, 0.5f, -0.25f, 0.25f);
        add_box(m, 0.25f, 0.5f, -0.5f, 0.5f, -0.25f, 0.25f);
        add_box(m, -0.25f, 0.25f, 0.2f, 0.5f, -0.25f, 0.25f);
    } else {
        return false;
    }
    return true;
}

// Wavefront OBJ: v, vt and f (polygons as fans). OBJ is right-handed with
// counterclockwise front faces; the engine is left-handed (z forward) with
// (b-a) x (c-a) outward, so z is negated and each triangle reversed.
static bool load_obj(MeshAsset &m, const std::string &path) {
    std::ifstream in(path);
    if (!in) { m.error = "cannot open " + path; return false; }
    std::vector<float> v, vt;
    std::map<std::pair<int, int>, int> remap;
    std::string line;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        std::istringstream s(line);
        std::string tag;
        s >> tag;
        if (tag == "v") {
            float x = 0, y = 0, z = 0;
            s >> x >> y >> z;
            v.insert(v.end(), { x, y, -z });
        } else if (tag == "vt") {
            float a = 0, b = 0;
            s >> a >> b;
            vt.insert(vt.end(), { a, 1.0f - b });
        } else if (tag == "f") {
            std::vector<int> corner;
            std::string tok;
            while (s >> tok) {
                int vi = 0, ti = 0;
                size_t slash = tok.find('/');
                vi = atoi(tok.substr(0, slash).c_str());
                if (slash != std::string::npos && slash + 1 < tok.size() && tok[slash + 1] != '/')
                    ti = atoi(tok.c_str() + slash + 1);
                int vcount = (int)v.size() / 3, tcount = (int)vt.size() / 2;
                vi = vi < 0 ? vcount + vi : vi - 1;
                ti = ti < 0 ? tcount + ti : ti - 1;
                if (vi < 0 || vi >= vcount) { m.error = "bad vertex index on line " + std::to_string(lineNo); return false; }
                if (ti >= tcount) ti = -1;
                auto key = std::make_pair(vi, ti);
                auto found = remap.find(key);
                int index;
                if (found != remap.end()) {
                    index = found->second;
                } else {
                    index = m.vertex_count();
                    if (index >= 65535) { m.error = "more than 65535 vertices"; return false; }
                    add_vertex(m, v[vi * 3], v[vi * 3 + 1], v[vi * 3 + 2], ti >= 0 ? vt[ti * 2] : 0.0f,
                               ti >= 0 ? vt[ti * 2 + 1] : 0.0f);
                    remap[key] = index;
                }
                corner.push_back(index);
            }
            for (size_t i = 1; i + 1 < corner.size(); ++i) add_triangle(m, corner[0], corner[i + 1], corner[i]);
        }
    }
    if (m.indices.empty()) { m.error = "no faces in " + path; return false; }
    return true;
}

// Smooth vertex normals: each vertex averages (by area) the faces around any
// vertex at the same position whose normal is within `crease` degrees of the
// vertex's own faces, so UV seams stay smooth and hard edges stay hard.
void mesh_compute_normals(MeshAsset &m, float crease_degrees) {
    int nv = m.vertex_count(), nt = m.triangle_count();
    m.normals.assign((size_t)nv * 3, 0.0f);
    if (!nv || !nt) return;
    std::vector<float> faceN((size_t)nt * 3);
    std::vector<std::vector<int>> facesOf(nv);
    for (int t = 0; t < nt; ++t) {
        const float *a = &m.positions[m.indices[t * 3] * 3], *b = &m.positions[m.indices[t * 3 + 1] * 3];
        const float *c = &m.positions[m.indices[t * 3 + 2] * 3];
        float e[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, f[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
        // (b - a) x (c - a): outward for the engine's front faces; length = 2 * area.
        faceN[t * 3] = e[1] * f[2] - e[2] * f[1];
        faceN[t * 3 + 1] = e[2] * f[0] - e[0] * f[2];
        faceN[t * 3 + 2] = e[0] * f[1] - e[1] * f[0];
        for (int k = 0; k < 3; ++k) facesOf[m.indices[t * 3 + k]].push_back(t);
    }
    // Vertices sharing a position (rounded), so seams average across.
    std::map<std::tuple<long, long, long>, std::vector<int>> samePos;
    auto key = [&](int i) {
        return std::make_tuple(std::lround(m.positions[i * 3] * 1e4f), std::lround(m.positions[i * 3 + 1] * 1e4f),
                               std::lround(m.positions[i * 3 + 2] * 1e4f));
    };
    for (int i = 0; i < nv; ++i) samePos[key(i)].push_back(i);
    float cosCrease = std::cos(crease_degrees * 3.14159265f / 180.0f);
    auto unit = [](const float *n, float *out) {
        float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int k = 0; k < 3; ++k) out[k] = l > 0 ? n[k] / l : 0.0f;
    };
    for (int i = 0; i < nv; ++i) {
        // The vertex's own direction: the sum of its faces.
        float own[3] = { 0, 0, 0 };
        for (int t : facesOf[i]) for (int k = 0; k < 3; ++k) own[k] += faceN[t * 3 + k];
        float ownU[3];
        unit(own, ownU);
        float sum[3] = { 0, 0, 0 };
        for (int j : samePos[key(i)])
            for (int t : facesOf[j]) {
                float fu[3];
                unit(&faceN[t * 3], fu);
                // (A face never uses two vertices at one position, so none counts twice.)
                if (fu[0] * ownU[0] + fu[1] * ownU[1] + fu[2] * ownU[2] < cosCrease) continue;
                for (int k = 0; k < 3; ++k) sum[k] += faceN[t * 3 + k];
            }
        unit(sum, &m.normals[i * 3]);
    }
}

bool mesh_load(MeshAsset &m, const std::string &project_dir) {
    // Terrain chunks are built from their terrain (terrain_build_meshes).
    if (m.source.rfind("terrain:", 0) == 0) return true;
    m.error.clear();
    m.positions.clear(); m.uvs.clear(); m.indices.clear(); m.normals.clear();
    bool ok;
    if (m.source.rfind("builtin:", 0) == 0) {
        ok = builtin_mesh(m, m.source.substr(8));
        if (!ok) m.error = "unknown built-in mesh " + m.source;
    } else {
        ok = load_obj(m, join_path(project_dir, m.source));
    }
    mesh_bounds(m);
    if (ok) mesh_compute_normals(m, 60.0f);
    return ok;
}

// ---- Scripts ----------------------------------------------------------------

std::string script_path(const Project &p, const std::string &name) {
    return p.dir + "\\scripts\\" + name + ".tc";
}

std::vector<std::string> project_scripts(const Project &p) {
    std::vector<std::string> names;
    WIN32_FIND_DATAA data;
    HANDLE h = FindFirstFileA((p.dir + "\\scripts\\*.tc").c_str(), &data);
    if (h != INVALID_HANDLE_VALUE) {
        do names.push_back(stem_of(data.cFileName));
        while (FindNextFileA(h, &data));
        FindClose(h);
    }
    std::sort(names.begin(), names.end());
    return names;
}

bool script_create(const Project &p, const std::string &name, std::string &error) {
    CreateDirectoryA((p.dir + "\\scripts").c_str(), nullptr);
    std::string path = script_path(p, name);
    if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    FILE *f = fopen(path.c_str(), "w");
    if (!f) { error = "cannot create " + path; return false; }
    const char *n = name.c_str();
    fprintf(f,
        "// %s.tc - an MPC3D script. It runs on the MPC-2350 and in the PC player.\n"
        "// Write Tiny-C: suffix float literals with f; no C library.\n"
        "//\n"
        "// Every function below is optional; delete the ones you do not need.\n"
        "// self: the object (x, y, z, yaw, pitch, roll in radians, sx, sy, sz,\n"
        "//       visible, param[4], vx, vy, vz, timer, state, mesh.rgb).\n"
        "//\n"
        "// Keys:   pf_key_down / pf_key_pressed / pf_key_released(PF_KEY_*), pf_next_char()\n"
        "// Mouse:  struct PfMouse m; pf_mouse(&m);  m.x m.y m.buttons m.pressed m.dx m.dy m.wheel\n"
        "// Files:  pf_file_read(\"save.dat\", &data, 0, sizeof data), pf_file_write(...)\n"
        "//         (names are in the project's data folder)\n"
        "// Sound:  pf_audio_play_wav(\"hit.wav\"), pf_audio_stop(), pf_audio_volume(0.5f)\n"
        "// Collision: game_move(self, dx, dy, dz) slides along solid objects and\n"
        "//         returns GAME_HIT_GROUND / _WALL / _CEILING bits; struct GameHit h;\n"
        "//         game_raycast(x, y, z, dx, dy, dz, max, &h); game_overlap(a, b);\n"
        "//         gamePlayer (feet position), gamePlayerGrounded\n"
        "// Spawn:  game_spawn(game_find(\"template\"), x, y, z) copies a template object;\n"
        "//         game_destroy(obj) removes one at the end of the frame\n"
        "// Scenes: game_load_scene(\"name\") switches after this frame\n"
        "// Camera: gameController = GAME_CONTROLLER_WALK / _THIRD / _PATH ...;\n"
        "//         game_camera_path_play(loop, then_controller)\n"
        "// Look:   eng_set_fog(0xBBGGRR, start, end), eng_set_sky(on, horizon, top)\n"
        "// Other:  game_find(\"name\"), gameCamera, gameTime, pf_random(),\n"
        "//         eng_random_range(lo, hi), pf_sin, pf_cos, pf_sqrt, eng_atan2\n"
        "// Draw (in %s_draw only): eng_draw_text(x, y, \"text\", scale, 0xBBGGRR),\n"
        "//         eng_draw_text_shadow / _centered, eng_draw_image(img, x, y, w, h, rgb, ENG_NO_KEY),\n"
        "//         pf_rect(x0, y0, x1, y1, 0xBBGGRR); build strings with\n"
        "//         eng_text_put(buf, \"Score \"), eng_text_int(p, n), eng_text_float(p, v, digits)\n"
        "\n"
        "// Once, before the first frame.\n"
        "void %s_start(struct GameObject *self) {\n"
        "}\n"
        "\n"
        "// Every frame. dt: seconds since the previous frame.\n"
        "void %s_update(struct GameObject *self, float dt) {\n"
        "}\n"
        "\n"
        "// Every frame after the 3D scene: draw HUD elements here.\n"
        "void %s_draw(struct GameObject *self) {\n"
        "}\n"
        "\n"
        "// Trigger colliders only: something (other; the player is game_find(\"player\"))\n"
        "// entered / left this object. Delete them if the object is not a trigger.\n"
        "void %s_touch(struct GameObject *self, struct GameObject *other) {\n"
        "}\n"
        "\n"
        "void %s_untouch(struct GameObject *self, struct GameObject *other) {\n"
        "}\n",
        n, n, n, n, n, n, n);
    fclose(f);
    return true;
}

// Whether `text` defines `void <fn>(`.
static bool defines_function(const std::string &text, const std::string &fn) {
    for (size_t at = text.find(fn); at != std::string::npos; at = text.find(fn, at + 1)) {
        size_t after = at + fn.size();
        while (after < text.size() && isspace((unsigned char)text[after])) ++after;
        if (after >= text.size() || text[after] != '(') continue;
        if (at > 0 && (isalnum((unsigned char)text[at - 1]) || text[at - 1] == '_')) continue;
        size_t before = at;
        while (before > 0 && isspace((unsigned char)text[before - 1])) --before;
        if (before >= 4 && text.compare(before - 4, 4, "void") == 0) return true;
    }
    return false;
}

unsigned script_functions(const Project &p, const std::string &name) {
    std::ifstream in(script_path(p, name));
    if (!in) return 0;
    std::stringstream buffer;
    buffer << in.rdbuf();
    std::string text = buffer.str();
    unsigned bits = 0;
    if (defines_function(text, name + "_start")) bits |= 1;
    if (defines_function(text, name + "_update")) bits |= 2;
    if (defines_function(text, name + "_draw")) bits |= 4;
    if (defines_function(text, name + "_touch")) bits |= 8;
    if (defines_function(text, name + "_untouch")) bits |= 16;
    return bits;
}

std::string data_dir(const Project &p) { return p.dir + "\\data"; }

bool copy_tree(const std::string &from, const std::string &to, bool only_newer, int &copied, std::string &error) {
    CreateDirectoryA(to.c_str(), nullptr);
    WIN32_FIND_DATAA data;
    HANDLE h = FindFirstFileA((from + "\\*").c_str(), &data);
    if (h == INVALID_HANDLE_VALUE) return true;   // Nothing to copy
    bool ok = true;
    do {
        std::string name = data.cFileName;
        if (name == "." || name == "..") continue;
        std::string src = from + "\\" + name, dst = to + "\\" + name;
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            ok = copy_tree(src, dst, only_newer, copied, error) && ok;
            continue;
        }
        if (only_newer) {
            WIN32_FILE_ATTRIBUTE_DATA existing;
            if (GetFileAttributesExA(dst.c_str(), GetFileExInfoStandard, &existing) &&
                CompareFileTime(&existing.ftLastWriteTime, &data.ftLastWriteTime) >= 0) continue;
        }
        if (CopyFileA(src.c_str(), dst.c_str(), FALSE)) ++copied;
        else { error = "cannot copy " + src; ok = false; }
    } while (FindNextFileA(h, &data));
    FindClose(h);
    return ok;
}

// ---- Terrains ---------------------------------------------------------------

// Value noise on an integer lattice, smoothly interpolated, several octaves.
static float lattice(int x, int z, int seed) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)z * 668265263u + (unsigned)seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xffffu) / 65535.0f * 2.0f - 1.0f;
}

static float value_noise(float x, float z, int seed) {
    int ix = (int)std::floor(x), iz = (int)std::floor(z);
    float fx = x - (float)ix, fz = z - (float)iz;
    float sx = fx * fx * (3.0f - 2.0f * fx), sz = fz * fz * (3.0f - 2.0f * fz);
    float a = lattice(ix, iz, seed), b = lattice(ix + 1, iz, seed);
    float c = lattice(ix, iz + 1, seed), d = lattice(ix + 1, iz + 1, seed);
    return (a + (b - a) * sx) + ((c + (d - c) * sx) - (a + (b - a) * sx)) * sz;
}

void terrain_generate(TerrainAsset &t) {
    t.cells = std::clamp(t.cells, 1, 512);
    int n = t.cells + 1;
    t.heights.assign((size_t)n * n, 0.0f);
    // Features about 1/4 of the terrain across, then finer octaves; the
    // middle is flattened a little so a start area is walkable.
    for (int z = 0; z < n; ++z)
        for (int x = 0; x < n; ++x) {
            float u = (float)x / (float)t.cells * 4.0f, v = (float)z / (float)t.cells * 4.0f;
            float h = 0.0f, amp = 1.0f, freq = 1.0f;
            for (int o = 0; o < 5; ++o) {
                h += value_noise(u * freq, v * freq, t.seed + o * 101) * amp;
                amp *= 0.5f;
                freq *= 2.0f;
            }
            float dx = (float)x / (float)t.cells - 0.5f, dz = (float)z / (float)t.cells - 0.5f;
            float flat = std::clamp(std::sqrt(dx * dx + dz * dz) * 5.0f, 0.15f, 1.0f);
            t.heights[(size_t)z * n + x] = h * 0.5f * t.height * flat;
        }
}

std::string terrain_chunk_mesh_name(const TerrainAsset &t, int cx, int cz) {
    return t.name + "_c" + std::to_string(cx) + "_" + std::to_string(cz);
}

static float terrain_height(const TerrainAsset &t, int x, int z) {
    int n = t.cells + 1;
    x = std::clamp(x, 0, t.cells);
    z = std::clamp(z, 0, t.cells);
    return t.heights[(size_t)z * n + x];
}

static void terrain_fill_chunk(const TerrainAsset &t, int cx, int cz, MeshAsset &m) {
    m.positions.clear(); m.uvs.clear(); m.indices.clear(); m.normals.clear();
    m.error.clear();
    int x0 = cx * kTerrainChunk, z0 = cz * kTerrainChunk;
    int w = std::min(kTerrainChunk, t.cells - x0), d = std::min(kTerrainChunk, t.cells - z0);
    if (w <= 0 || d <= 0 || t.heights.empty()) { m.error = "empty terrain chunk"; return; }
    float cell = t.cell_size(), half = 0.5f * t.size;
    for (int z = 0; z <= d; ++z)
        for (int x = 0; x <= w; ++x) {
            int gx = x0 + x, gz = z0 + z;
            m.positions.insert(m.positions.end(), { -half + (float)gx * cell, terrain_height(t, gx, gz), -half + (float)gz * cell });
            // UVs in chunk widths, continuous across chunks (the texture
            // repeats `tiling` times per chunk).
            m.uvs.insert(m.uvs.end(), { (float)gx / (float)kTerrainChunk, (float)(t.cells - gz) / (float)kTerrainChunk });
            // The normal from the whole heightmap, so chunk edges match.
            float nx = terrain_height(t, gx - 1, gz) - terrain_height(t, gx + 1, gz);
            float nz = terrain_height(t, gx, gz - 1) - terrain_height(t, gx, gz + 1);
            float ny = 2.0f * cell;
            float l = std::sqrt(nx * nx + ny * ny + nz * nz);
            m.normals.insert(m.normals.end(), { nx / l, ny / l, nz / l });
        }
    int n = w + 1;
    for (int z = 0; z < d; ++z)
        for (int x = 0; x < w; ++x) {
            // Seen from above with +z away from the viewer: far-left, far-right,
            // near-right, near-left (eng_build_grid's winding).
            uint16_t fl = (uint16_t)((z + 1) * n + x), fr = (uint16_t)((z + 1) * n + x + 1);
            uint16_t nr = (uint16_t)(z * n + x + 1), nl = (uint16_t)(z * n + x);
            m.indices.insert(m.indices.end(), { fl, fr, nr, fl, nr, nl });
        }
    mesh_bounds(m);
}

void terrain_build_meshes(Project &p, TerrainAsset &t) {
    for (int cz = 0; cz < t.chunks(); ++cz)
        for (int cx = 0; cx < t.chunks(); ++cx) {
            std::string name = terrain_chunk_mesh_name(t, cx, cz);
            MeshAsset *m = p.find_mesh(name);
            if (!m) {
                p.meshes.emplace_back();
                m = &p.meshes.back();
                m->name = name;
                m->source = "terrain:" + t.name + ":" + std::to_string(cx) + ":" + std::to_string(cz);
            }
            terrain_fill_chunk(t, cx, cz, *m);
        }
}

void terrain_rebuild_chunk(Project &p, TerrainAsset &t, int cx, int cz) {
    if (cx < 0 || cz < 0 || cx >= t.chunks() || cz >= t.chunks()) return;
    MeshAsset *m = p.find_mesh(terrain_chunk_mesh_name(t, cx, cz));
    if (m) terrain_fill_chunk(t, cx, cz, *m);
}

static std::string terrain_file(const Project &p, const TerrainAsset &t) {
    return p.dir + "\\terrains\\" + t.name + ".hmap";
}

// The .hmap file: "MPCH", cells (int32), size (float), then the heights.
bool terrain_save_heights(const Project &p, const TerrainAsset &t, std::string &error) {
    CreateDirectoryA((p.dir + "\\terrains").c_str(), nullptr);
    std::string path = terrain_file(p, t);
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) { error = "cannot write " + path; return false; }
    int32_t cells = t.cells;
    fwrite("MPCH", 1, 4, f);
    fwrite(&cells, 4, 1, f);
    fwrite(&t.size, 4, 1, f);
    fwrite(t.heights.data(), 4, t.heights.size(), f);
    bool ok = !ferror(f);
    fclose(f);
    if (!ok) error = "cannot write " + path;
    return ok;
}

static bool terrain_load_heights(const Project &p, TerrainAsset &t) {
    FILE *f = fopen(terrain_file(p, t).c_str(), "rb");
    if (!f) return false;
    char magic[4];
    int32_t cells = 0;
    float size = 0;
    bool ok = fread(magic, 1, 4, f) == 4 && !memcmp(magic, "MPCH", 4) && fread(&cells, 4, 1, f) == 1 &&
              fread(&size, 4, 1, f) == 1 && cells == t.cells;
    if (ok) {
        t.heights.resize((size_t)(cells + 1) * (cells + 1));
        ok = fread(t.heights.data(), 4, t.heights.size(), f) == t.heights.size();
    }
    fclose(f);
    return ok;
}

// ---- Scenes -------------------------------------------------------------------

void project_store_scene(Project &p) {
    if (p.scenes.empty()) p.scenes.emplace_back();
    p.scene = std::clamp(p.scene, 0, (int)p.scenes.size() - 1);
    p.scenes[p.scene].settings = p.settings;
    p.scenes[p.scene].objects = p.objects;
}

void project_switch_scene(Project &p, int index) {
    if (index < 0 || index >= (int)p.scenes.size() || index == p.scene) return;
    project_store_scene(p);
    p.scene = index;
    p.settings = p.scenes[index].settings;
    p.objects = p.scenes[index].objects;
}

int project_add_scene(Project &p, const std::string &name) {
    project_store_scene(p);
    Scene s;
    s.name = name;
    s.settings = p.settings;
    p.scenes.push_back(s);
    return (int)p.scenes.size() - 1;
}

const SceneSettings &scene_settings(const Project &p, int index) {
    return index == p.scene ? p.settings : p.scenes[index].settings;
}

const std::vector<SceneObject> &scene_objects(const Project &p, int index) {
    return index == p.scene ? p.objects : p.scenes[index].objects;
}

// ---- The .mpc3d file --------------------------------------------------------
//
//   mpc3d 1
//   texture <name> <source> / mesh <name> <source> / terrain <name> <size> <cells> <height> <seed>
//   scene <name>            (settings and objects that follow belong to it;
//                            a file without one has a single scene "main")
//   sky / ambient / light / player / body / fog / skygrad / third / path   (settings)
//   object <name> ... end   (an object block)

static std::string rest_of(std::istringstream &s) {
    std::string rest;
    std::getline(s, rest);
    size_t a = rest.find_first_not_of(" \t"), b = rest.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : rest.substr(a, b - a + 1);
}

static std::string full_path(const std::string &path) {
    char full[MAX_PATH];
    DWORD n = GetFullPathNameA(path.c_str(), MAX_PATH, full, nullptr);
    return (n && n < MAX_PATH) ? std::string(full) : path;
}

// One line of an object block. Returns false for an unknown key.
static bool read_object_line(SceneObject *obj, const std::string &key, std::istringstream &s) {
    std::string word;
    if (key == "mesh") { s >> obj->mesh; }
    else if (key == "texture") { s >> word; obj->texture = word == "-" ? "" : word; }
    else if (key == "script") { s >> word; obj->script = word == "-" ? "" : word; }
    else if (key == "pos") s >> obj->pos[0] >> obj->pos[1] >> obj->pos[2];
    else if (key == "rot") s >> obj->rot[0] >> obj->rot[1] >> obj->rot[2];
    else if (key == "scale") s >> obj->scale[0] >> obj->scale[1] >> obj->scale[2];
    else if (key == "color") s >> obj->color[0] >> obj->color[1] >> obj->color[2];
    else if (key == "tiling") s >> obj->tiling[0] >> obj->tiling[1];
    else if (key == "flags") { int a = 1, b = 1, c = 1; s >> a >> b >> c; obj->lit = a; obj->cull = b; obj->visible = c; }
    else if (key == "look") {
        int smooth = 0, billboard = 0, tpl = 0;
        s >> smooth >> billboard >> tpl;
        obj->smooth = smooth != 0;
        obj->billboard = std::clamp(billboard, 0, 2);
        obj->is_template = tpl != 0;
    }
    else if (key == "behaviour") {
        s >> obj->behaviour >> obj->params[0] >> obj->params[1] >> obj->params[2] >> obj->params[3];
        obj->behaviour = std::clamp(obj->behaviour, 0, (int)BehaviourCount - 1);
    }
    else if (key == "collider") {
        int trigger = 0, autoFit = 1;
        std::string mesh;
        s >> obj->collider >> trigger >> autoFit >> obj->col_center[0] >> obj->col_center[1] >> obj->col_center[2] >>
            obj->col_size[0] >> obj->col_size[1] >> obj->col_size[2] >> obj->hull_verts >> obj->decomp_resolution >>
            obj->decomp_pieces >> obj->decomp_concavity >> mesh;
        obj->trigger = trigger != 0;
        obj->collider_auto = autoFit != 0;
        obj->col_mesh = mesh == "-" ? "" : mesh;
        obj->collider = std::clamp(obj->collider, 0, (int)ColliderTypeCount - 1);
    }
    else return false;
    return true;
}

static void write_object(FILE *f, const SceneObject &o) {
    fprintf(f, "\nobject %s\n", o.name.c_str());
    fprintf(f, "  mesh %s\n", o.mesh.c_str());
    fprintf(f, "  texture %s\n", o.texture.empty() ? "-" : o.texture.c_str());
    fprintf(f, "  script %s\n", o.script.empty() ? "-" : o.script.c_str());
    fprintf(f, "  pos %g %g %g\n", o.pos[0], o.pos[1], o.pos[2]);
    fprintf(f, "  rot %g %g %g\n", o.rot[0], o.rot[1], o.rot[2]);
    fprintf(f, "  scale %g %g %g\n", o.scale[0], o.scale[1], o.scale[2]);
    fprintf(f, "  color %g %g %g\n", o.color[0], o.color[1], o.color[2]);
    fprintf(f, "  tiling %g %g\n", o.tiling[0], o.tiling[1]);
    fprintf(f, "  flags %d %d %d\n", o.lit ? 1 : 0, o.cull ? 1 : 0, o.visible ? 1 : 0);
    if (o.smooth || o.billboard || o.is_template)
        fprintf(f, "  look %d %d %d\n", o.smooth ? 1 : 0, o.billboard, o.is_template ? 1 : 0);
    fprintf(f, "  behaviour %d %g %g %g %g\n", o.behaviour, o.params[0], o.params[1], o.params[2], o.params[3]);
    if (o.collider != ColliderNone)
        fprintf(f, "  collider %d %d %d %g %g %g %g %g %g %d %d %d %g %s\n", o.collider, o.trigger ? 1 : 0,
                o.collider_auto ? 1 : 0, o.col_center[0], o.col_center[1], o.col_center[2], o.col_size[0],
                o.col_size[1], o.col_size[2], o.hull_verts, o.decomp_resolution, o.decomp_pieces,
                o.decomp_concavity, o.col_mesh.empty() ? "-" : o.col_mesh.c_str());
    fprintf(f, "end\n");
}

// One settings line. Returns false for an unknown key.
static bool read_settings_line(SceneSettings &st, const std::string &key, std::istringstream &s) {
    if (key == "sky") s >> st.sky[0] >> st.sky[1] >> st.sky[2];
    else if (key == "ambient") s >> st.ambient;
    else if (key == "body") {
        int collides = 1;
        s >> collides >> st.player_height >> st.player_radius >> st.player_eye >> st.jump_speed >> st.gravity >>
            st.max_slope >> st.step_height;
        st.player_collides = collides != 0;
    }
    else if (key == "light") s >> st.light[0] >> st.light[1] >> st.light[2];
    else if (key == "player") {
        int fps = 1, mouseLook = 0;
        s >> st.player_pos[0] >> st.player_pos[1] >> st.player_pos[2] >> st.player_yaw >> st.player_pitch >>
            st.fov >> st.controller >> st.move_speed >> fps;
        if (!(s >> mouseLook)) mouseLook = 0;   // Absent in older files
        st.show_fps = fps != 0;
        st.mouse_look = mouseLook != 0;
        st.controller = std::clamp(st.controller, 0, (int)ControllerCount - 1);
    }
    else if (key == "fog") { int on = 0; s >> on >> st.fog_start >> st.fog_end; st.fog = on != 0; }
    else if (key == "skygrad") { int on = 0; s >> on >> st.sky_top[0] >> st.sky_top[1] >> st.sky_top[2]; st.sky_gradient = on != 0; }
    else if (key == "third") {
        std::string avatar;
        s >> st.third_distance >> st.third_height >> avatar;
        st.avatar = avatar == "-" ? "" : avatar;
    }
    else if (key == "path") {
        int loop = 1;
        s >> loop >> st.path_then;
        st.path_loop = loop != 0;
        st.path_then = std::clamp(st.path_then, 0, (int)ControllerPath - 1);
    }
    else return false;
    return true;
}

static void write_settings(FILE *f, const SceneSettings &st) {
    fprintf(f, "sky %g %g %g\n", st.sky[0], st.sky[1], st.sky[2]);
    fprintf(f, "ambient %g\n", st.ambient);
    fprintf(f, "body %d %g %g %g %g %g %g %g\n", st.player_collides ? 1 : 0, st.player_height, st.player_radius,
            st.player_eye, st.jump_speed, st.gravity, st.max_slope, st.step_height);
    fprintf(f, "light %g %g %g\n", st.light[0], st.light[1], st.light[2]);
    fprintf(f, "player %g %g %g %g %g %g %d %g %d %d\n", st.player_pos[0], st.player_pos[1], st.player_pos[2],
            st.player_yaw, st.player_pitch, st.fov, st.controller, st.move_speed, st.show_fps ? 1 : 0,
            st.mouse_look ? 1 : 0);
    fprintf(f, "fog %d %g %g\n", st.fog ? 1 : 0, st.fog_start, st.fog_end);
    fprintf(f, "skygrad %d %g %g %g\n", st.sky_gradient ? 1 : 0, st.sky_top[0], st.sky_top[1], st.sky_top[2]);
    fprintf(f, "third %g %g %s\n", st.third_distance, st.third_height, st.avatar.empty() ? "-" : st.avatar.c_str());
    fprintf(f, "path %d %d\n", st.path_loop ? 1 : 0, st.path_then);
}

bool project_load(Project &p, const std::string &relative, std::string &error) {
    std::string path = full_path(relative);
    std::ifstream in(path);
    if (!in) { error = "cannot open " + path; return false; }
    Project fresh;
    fresh.path = path;
    fresh.dir = dir_of(path);
    fresh.name = make_identifier(stem_of(path));
    fresh.scenes.emplace_back();
    fresh.scenes[0].name = "main";
    bool explicitScenes = false;
    std::string line;
    SceneObject *obj = nullptr;
    int lineNo = 0;
    bool header = false;
    while (std::getline(in, line)) {
        ++lineNo;
        std::istringstream s(line);
        std::string key;
        if (!(s >> key) || key[0] == '#') continue;
        if (!header) {
            if (key != "mpc3d") { error = path + " is not an MPC3D project"; return false; }
            header = true;
            continue;
        }
        Scene &scene = fresh.scenes.back();
        if (obj) {
            if (key == "end") { obj = nullptr; continue; }
            read_object_line(obj, key, s);
            continue;
        }
        if (read_settings_line(scene.settings, key, s)) continue;
        if (key == "scene") {
            std::string name = rest_of(s);
            if (name.empty()) name = "scene";
            if (!explicitScenes && scene.objects.empty()) {
                // The first scene line names the implicit scene (keeping any
                // settings read before it).
                scene.name = make_identifier(name);
            } else {
                Scene next;
                next.name = make_identifier(name);
                next.settings = scene.settings;
                fresh.scenes.push_back(next);
            }
            explicitScenes = true;
        } else if (key == "texture") {
            TextureAsset t;
            s >> t.name;
            t.source = rest_of(s);
            fresh.textures.push_back(t);
        } else if (key == "mesh") {
            MeshAsset m;
            s >> m.name;
            m.source = rest_of(s);
            fresh.meshes.push_back(m);
        } else if (key == "terrain") {
            TerrainAsset t;
            s >> t.name >> t.size >> t.cells >> t.height >> t.seed;
            fresh.terrains.push_back(t);
        } else if (key == "object") {
            scene.objects.emplace_back();
            obj = &scene.objects.back();
            s >> obj->name;
        } else {
            error = path + ":" + std::to_string(lineNo) + ": unknown entry '" + key + "'";
            return false;
        }
    }
    for (auto &t : fresh.textures) texture_load(t, fresh.dir);
    for (auto &m : fresh.meshes) mesh_load(m, fresh.dir);
    for (auto &t : fresh.terrains) {
        if (!terrain_load_heights(fresh, t)) terrain_generate(t);
        terrain_build_meshes(fresh, t);
    }
    fresh.scene = 0;
    fresh.settings = fresh.scenes[0].settings;
    fresh.objects = fresh.scenes[0].objects;
    p = std::move(fresh);
    return true;
}

bool project_save(const Project &p, std::string &error) {
    std::string temp = p.path + ".tmp";
    FILE *f = fopen(temp.c_str(), "w");
    if (!f) { error = "cannot write " + temp; return false; }
    fprintf(f, "mpc3d 1\n\n");
    for (auto &t : p.textures) fprintf(f, "texture %s %s\n", t.name.c_str(), t.source.c_str());
    for (auto &m : p.meshes) fprintf(f, "mesh %s %s\n", m.name.c_str(), m.source.c_str());
    for (auto &t : p.terrains)
        fprintf(f, "terrain %s %g %d %g %d\n", t.name.c_str(), t.size, t.cells, t.height, t.seed);
    int count = std::max(1, (int)p.scenes.size());
    for (int i = 0; i < count; ++i) {
        std::string name = i < (int)p.scenes.size() && !p.scenes[i].name.empty() ? p.scenes[i].name : "main";
        fprintf(f, "\nscene %s\n", name.c_str());
        bool edited = p.scenes.empty() || i == p.scene;
        write_settings(f, edited ? p.settings : p.scenes[i].settings);
        for (auto &o : edited ? p.objects : p.scenes[i].objects) write_object(f, o);
    }
    bool ok = !ferror(f);
    fclose(f);
    if (!ok || !MoveFileExA(temp.c_str(), p.path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        error = "cannot write " + p.path;
        return false;
    }
    for (auto &t : p.terrains)
        if (!terrain_save_heights(p, t, error)) return false;
    return true;
}

// ---- Prefabs --------------------------------------------------------------------

static std::string prefab_path(const Project &p, const std::string &name) {
    return p.dir + "\\prefabs\\" + name + ".prefab";
}

bool prefab_save(const Project &p, const std::string &name, const std::vector<SceneObject> &objects, std::string &error) {
    CreateDirectoryA((p.dir + "\\prefabs").c_str(), nullptr);
    std::string path = prefab_path(p, name);
    FILE *f = fopen(path.c_str(), "w");
    if (!f) { error = "cannot write " + path; return false; }
    fprintf(f, "mpc3d-prefab 1\n");
    for (auto &o : objects) write_object(f, o);
    bool ok = !ferror(f);
    fclose(f);
    if (!ok) error = "cannot write " + path;
    return ok;
}

bool prefab_load(const Project &p, const std::string &name, std::vector<SceneObject> &objects, std::string &error) {
    std::string path = prefab_path(p, name);
    std::ifstream in(path);
    if (!in) { error = "cannot open " + path; return false; }
    objects.clear();
    std::string line;
    SceneObject *obj = nullptr;
    bool header = false;
    while (std::getline(in, line)) {
        std::istringstream s(line);
        std::string key;
        if (!(s >> key) || key[0] == '#') continue;
        if (!header) {
            if (key != "mpc3d-prefab") { error = path + " is not an MPC3D prefab"; return false; }
            header = true;
            continue;
        }
        if (obj) {
            if (key == "end") obj = nullptr;
            else read_object_line(obj, key, s);
        } else if (key == "object") {
            objects.emplace_back();
            obj = &objects.back();
            s >> obj->name;
        }
    }
    return true;
}

std::vector<std::string> project_prefabs(const Project &p) {
    std::vector<std::string> names;
    WIN32_FIND_DATAA data;
    HANDLE h = FindFirstFileA((p.dir + "\\prefabs\\*.prefab").c_str(), &data);
    if (h != INVALID_HANDLE_VALUE) {
        do names.push_back(stem_of(data.cFileName));
        while (FindNextFileA(h, &data));
        FindClose(h);
    }
    std::sort(names.begin(), names.end());
    return names;
}

bool project_create(Project &p, const std::string &relative, std::string &error) {
    std::string path = full_path(relative);
    Project fresh;
    fresh.path = path;
    fresh.dir = dir_of(path);
    fresh.name = make_identifier(stem_of(path));
    CreateDirectoryA(fresh.dir.c_str(), nullptr);
    CreateDirectoryA((fresh.dir + "\\scripts").c_str(), nullptr);
    CreateDirectoryA((fresh.dir + "\\data").c_str(), nullptr);
    for (auto &kind : builtin_textures()) {
        TextureAsset t;
        t.name = kind;
        t.source = "builtin:" + kind;
        texture_load(t, fresh.dir);
        fresh.textures.push_back(t);
    }
    for (auto &kind : builtin_meshes()) {
        MeshAsset m;
        m.name = kind;
        m.source = "builtin:" + kind;
        mesh_load(m, fresh.dir);
        fresh.meshes.push_back(m);
    }
    SceneObject floor;
    floor.name = "floor";
    floor.mesh = "plane";
    floor.texture = "checker";
    floor.scale[0] = 24; floor.scale[2] = 24;
    floor.tiling[0] = 12; floor.tiling[1] = 12;
    fresh.objects.push_back(floor);
    SceneObject crate;
    crate.name = "crate";
    crate.mesh = "cube";
    crate.texture = "crate";
    crate.pos[1] = 0.5f;
    fresh.objects.push_back(crate);
    fresh.scenes.emplace_back();
    fresh.scenes[0].name = "main";
    project_store_scene(fresh);
    p = std::move(fresh);
    return project_save(p, error);
}
