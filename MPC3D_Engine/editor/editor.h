#pragma once

// MPC3D editor: project data model, assets and code generation.

#include <cstdint>
#include <string>
#include <vector>

// ---- Limits shared with the engine and the device ----------------------------

constexpr int kMaxImages = 256;          // PF_MAX_IMAGES
constexpr int kMaxObjects = 256;         // GAME_MAX_OBJECTS
constexpr int kMaxMeshVertices = 2048;   // ENG_MAX_VERTICES
constexpr int kMaxTextureSide = 1024;
constexpr uint16_t kKey565 = 0xF81F;     // Transparent texel value (magenta)
constexpr int kMaxScenes = 16;           // GAME_MAX_SCENES
constexpr int kMaxEmitters = 8;          // GAME_MAX_EMITTERS
constexpr int kTerrainChunk = 32;        // Terrain cells per chunk side (33 x 33 vertices)

// ---- Assets -----------------------------------------------------------------

struct TextureAsset {
    std::string name;      // C identifier, unique in the project
    std::string source;    // "builtin:<kind>" or a path relative to the project
    int width = 0;
    int height = 0;
    std::vector<uint16_t> pixels;   // RGB565, row by row
    bool keyed = false;             // Has transparent (kKey565) texels
    int image = -1;                 // Scene-view renderer handle
    unsigned preview = 0;           // RGBA GL texture for the asset panel
    std::string error;
};

struct MeshAsset {
    std::string name;
    std::string source;    // "builtin:<kind>" or a .obj path relative to the project
    std::vector<float> positions;   // x, y, z
    std::vector<float> uvs;         // u, v: 0..1 spans the texture once
    std::vector<uint16_t> indices;  // Front faces clockwise from outside
    std::vector<float> normals;     // x, y, z per vertex (smooth, hard edges kept by angle)
    float bmin[3] = { 0, 0, 0 };
    float bmax[3] = { 0, 0, 0 };
    std::string error;
    int vertex_count() const { return (int)positions.size() / 3; }
    int triangle_count() const { return (int)indices.size() / 3; }
};

// A heightmap terrain. Its chunks (kTerrainChunk cells a side) are ordinary
// mesh assets with source "terrain:<name>:<cx>:<cz>", built from the heights,
// so the scene view, colliders and codegen treat them like any mesh.
struct TerrainAsset {
    std::string name;
    float size = 64.0f;            // World units along each side
    int cells = 64;                // Cells along each side
    float height = 8.0f;           // Noise amplitude when generated
    int seed = 1;
    std::vector<float> heights;    // (cells + 1)^2, row by row (z), in world units
    std::string error;
    float cell_size() const { return size / (float)cells; }
    int chunks() const { return (cells + kTerrainChunk - 1) / kTerrainChunk; }
};

// ---- Scene ------------------------------------------------------------------

enum Behaviour {
    BehaviourNone = 0, BehaviourSpin = 1, BehaviourBob = 2, BehaviourParticles = 3, BehaviourCameraKey = 4,
    BehaviourCount
};
enum Controller {
    ControllerNone = 0, ControllerFly = 1, ControllerWalk = 2, ControllerThird = 3, ControllerPath = 4, ControllerCount
};
enum ColliderType {
    ColliderNone = 0, ColliderBox, ColliderSphere, ColliderCapsule, ColliderHull, ColliderMesh,
    ColliderDecomposed, ColliderTypeCount
};

struct SceneObject {
    std::string name;
    std::string mesh;
    std::string texture;       // Empty: untextured
    std::string script;        // Empty: none; else scripts/<script>.tc
    float pos[3] = { 0, 0, 0 };
    float rot[3] = { 0, 0, 0 };   // Yaw, pitch, roll in degrees
    float scale[3] = { 1, 1, 1 };
    float color[3] = { 1, 1, 1 }; // 0..1 RGB
    float tiling[2] = { 1, 1 };   // Texture repeats across the mesh's 0..1 UVs
    bool lit = true;
    bool cull = true;
    bool visible = true;
    bool smooth = false;            // Per-vertex lighting from the mesh's normals
    int billboard = 0;              // 0 mesh; 1 upright billboard of the texture; 2 facing the camera
    bool is_template = false;       // Not in the game itself: scripts copy it with game_spawn
    int behaviour = BehaviourNone;
    float params[4] = { 0, 0, 0, 0 };
    // Collision. Sizes are in the mesh's space (before the object's scale).
    int collider = ColliderNone;
    bool trigger = false;           // Reports what enters instead of blocking
    bool collider_auto = true;      // Fit box / sphere / capsule to the mesh
    float col_center[3] = { 0, 0, 0 };
    float col_size[3] = { 1, 1, 1 };  // Box: size; sphere: [0] radius; capsule: [0] radius, [1] height
    std::string col_mesh;           // Triangle mesh: another mesh asset ("" = the object's)
    int hull_verts = 24;            // Hull and decomposition pieces: vertex budget
    int decomp_resolution = 32;
    int decomp_pieces = 12;
    float decomp_concavity = 0.02f;
};

struct SceneSettings {
    float sky[3] = { 0.23f, 0.42f, 0.54f };
    float ambient = 0.35f;
    float light[3] = { -0.4f, 0.9f, -0.6f };
    float player_pos[3] = { 0.0f, 1.6f, -6.0f };
    float player_yaw = 0.0f;       // Degrees
    float player_pitch = 10.0f;
    float fov = 90.0f;
    int controller = ControllerFly;
    float move_speed = 3.5f;
    bool show_fps = true;
    bool mouse_look = false;      // The controller turns with the mouse (relative mode)
    // The player's body (a capsule standing on its feet).
    bool player_collides = true;
    float player_height = 1.8f;
    float player_radius = 0.35f;
    float player_eye = 1.6f;      // Above the feet
    float jump_speed = 5.5f;
    float gravity = 16.0f;
    float max_slope = 45.0f;      // Degrees
    float step_height = 0.35f;
    // Distance fog and the sky gradient (horizon = the sky color).
    bool fog = false;
    float fog_start = 10.0f;
    float fog_end = 60.0f;
    bool sky_gradient = false;
    float sky_top[3] = { 0.10f, 0.22f, 0.45f };
    // Third-person controller.
    float third_distance = 4.0f;
    float third_height = 1.4f;
    std::string avatar;           // Object shown at the player (third person), or empty
    // Camera path controller: loops, or hands over to this controller at the end.
    bool path_loop = true;
    int path_then = ControllerWalk;
};

struct Scene {
    std::string name;
    SceneSettings settings;
    std::vector<SceneObject> objects;
};

struct Project {
    std::string path;      // The .mpc3d file
    std::string dir;       // Its folder
    std::string name;      // Game name (from the file name)
    // The scene being edited lives in settings/objects; scenes[scene] is its
    // stored copy, refreshed by project_store_scene (save does it itself).
    SceneSettings settings;
    std::vector<SceneObject> objects;
    std::vector<Scene> scenes;     // At least one
    int scene = 0;
    std::vector<TextureAsset> textures;
    std::vector<MeshAsset> meshes;
    std::vector<TerrainAsset> terrains;

    TextureAsset *find_texture(const std::string &n);
    MeshAsset *find_mesh(const std::string &n);
    TerrainAsset *find_terrain(const std::string &n);
    int find_object(const std::string &n) const;
};

// project.cpp
std::string make_identifier(const std::string &text);
std::string unique_object_name(const Project &p, const std::string &base);
std::string unique_asset_name(const Project &p, const std::string &base);
bool project_load(Project &p, const std::string &path, std::string &error);
// Scenes: copy the edited scene into scenes[scene]; switch the edited scene;
// add an empty scene (with the current settings) and return its index.
void project_store_scene(Project &p);
void project_switch_scene(Project &p, int index);
int project_add_scene(Project &p, const std::string &name);
// The scene's settings and objects whether or not it is the one edited.
const SceneSettings &scene_settings(const Project &p, int index);
const std::vector<SceneObject> &scene_objects(const Project &p, int index);
// Prefabs: groups of objects saved as prefabs/<name>.prefab (same object
// blocks as the project file).
bool prefab_save(const Project &p, const std::string &name, const std::vector<SceneObject> &objects, std::string &error);
bool prefab_load(const Project &p, const std::string &name, std::vector<SceneObject> &objects, std::string &error);
std::vector<std::string> project_prefabs(const Project &p);
// Terrains: generated from noise; chunk meshes rebuilt from the heights;
// heights saved in terrains/<name>.hmap next to the project.
void terrain_generate(TerrainAsset &t);
std::string terrain_chunk_mesh_name(const TerrainAsset &t, int cx, int cz);
// Adds (or refreshes) the terrain's chunk meshes in p.meshes.
void terrain_build_meshes(Project &p, TerrainAsset &t);
// Rebuilds one chunk's mesh after its heights changed.
void terrain_rebuild_chunk(Project &p, TerrainAsset &t, int cx, int cz);
bool terrain_save_heights(const Project &p, const TerrainAsset &t, std::string &error);
// Smooth normals for a mesh, averaging faces within `crease` degrees.
void mesh_compute_normals(MeshAsset &m, float crease_degrees);
bool project_save(const Project &p, std::string &error);
// A new project with built-in assets, a floor and a crate, saved at path.
bool project_create(Project &p, const std::string &path, std::string &error);
// Fills pixels/size (or error) from source.
bool texture_load(TextureAsset &t, const std::string &project_dir);
bool mesh_load(MeshAsset &m, const std::string &project_dir);
std::vector<std::string> builtin_textures();
std::vector<std::string> builtin_meshes();
std::vector<std::string> project_scripts(const Project &p);
// Creates scripts/<name>.tc from a template if it does not exist.
bool script_create(const Project &p, const std::string &name, std::string &error);
std::string script_path(const Project &p, const std::string &name);
// The functions a script defines: bit 0 <name>_start, 1 _update, 2 _draw,
// 3 _touch, 4 _untouch.
unsigned script_functions(const Project &p, const std::string &name);
// The game's data folder (files the game reads with pf_file_* / pf_audio_play_wav).
std::string data_dir(const Project &p);
// Copies a folder tree; with only_newer, skips files whose copy is not older.
bool copy_tree(const std::string &from, const std::string &to, bool only_newer, int &copied, std::string &error);
std::string relative_path(const std::string &from_dir, const std::string &path);

// codegen.cpp
// Writes the project as one Tiny-C file for NARMCC and MSVC. Warnings are
// device problems worth showing (but the game still builds).
bool codegen_write(const Project &p, const std::string &out_path, std::string &error,
                   std::vector<std::string> &warnings);
bool needs_repeat(const SceneObject &o, const MeshAsset *m);
bool is_pow2(int n);
// The texture addressing (PF_U_REPEAT | PF_V_REPEAT) the game uses for an
// object; the scene view uses the same, so both look alike.
unsigned object_addressing(const SceneObject &o, const MeshAsset *m, const TextureAsset *t);
// The object's color as 0xBBGGRR.
unsigned object_rgb(const SceneObject &o);

// The collider an object gets in the game, as codegen writes it: shapes in
// the object's space with its scale applied (the game moves them rigidly).
struct Hull;
struct GridMesh;
struct RuntimeShape {
    int type;                     // COL_SPHERE 1, COL_BOX 2, COL_CAPSULE 3, COL_HULL 4, COL_MESH 5
    float c[3] = { 0, 0, 0 };
    float h[3] = { 0, 0, 0 };
    std::vector<float> verts;     // Hull: vertices; mesh: scaled vertices
    std::vector<float> planes;    // Hull
    std::vector<int> edges;       // Hull: wireframe
    std::vector<uint16_t> tris;   // Mesh
};
// Fills shapes; note explains a problem (empty when fine).
void collider_shapes(Project &p, const SceneObject &o, std::vector<RuntimeShape> &shapes, std::string &note);
extern const char *const kColliderNames[ColliderTypeCount];
