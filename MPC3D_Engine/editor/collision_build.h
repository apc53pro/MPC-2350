#pragma once

// collision_build.cpp - collision data the editor prepares on the PC so the
// device never does the heavy work: convex hulls (with a vertex budget),
// automatic convex decomposition of concave meshes, and triangle-mesh grids.

#include <cstdint>
#include <string>
#include <vector>

struct MeshAsset;

struct Hull {
    std::vector<float> verts;     // x, y, z
    std::vector<float> planes;    // nx, ny, nz, d (outward; inside: n.p <= d)
    std::vector<int> edges;       // Vertex index pairs between non-coplanar faces
    float volume = 0.0f;
    int vertex_count() const { return (int)verts.size() / 3; }
};

// The convex hull of points, simplified to at most max_verts vertices (the
// points extreme along evenly spread directions). Flat point sets get a thin
// thickness. Returns false for fewer than 4 distinct points.
bool build_hull(const std::vector<float> &points, int max_verts, Hull &out);

struct DecomposeParams {
    int resolution = 32;          // Voxels along the mesh's longest side
    int max_pieces = 12;
    int max_verts = 24;           // Per piece
    float concavity = 0.02f;      // Stop splitting a piece when its hull exceeds
                                  // its volume by less than this fraction of the mesh volume
};

struct DecomposeResult {
    std::vector<Hull> pieces;
    float mesh_volume = 0.0f;     // Voxelized
    float hull_volume = 0.0f;     // Sum over pieces
    int voxels = 0;
    double milliseconds = 0.0;
    std::string note;             // e.g. "mesh is not closed: decomposed its shell"
};

// Approximate convex decomposition, in mesh space. Cached by mesh content and
// parameters, so calling it every frame is cheap.
const DecomposeResult &decompose(const MeshAsset &mesh, const DecomposeParams &params);
// The hull of a mesh's vertices (cached likewise).
const Hull &mesh_hull(const MeshAsset &mesh, int max_verts);

// A triangle mesh with a uniform grid of triangle lists (engine's ColMesh).
struct GridMesh {
    std::vector<float> verts;
    std::vector<uint16_t> tris;
    float bmin[3] = { 0, 0, 0 };
    float bmax[3] = { 0, 0, 0 };
    float cell = 1.0f;
    int nx = 1, ny = 1, nz = 1;
    std::vector<uint32_t> starts;   // nx*ny*nz + 1
    std::vector<uint16_t> list;
};

// Builds the grid for (already scaled) vertices and triangles.
void build_grid(const std::vector<float> &verts, const std::vector<uint16_t> &tris, GridMesh &out);
