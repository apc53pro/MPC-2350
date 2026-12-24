// editor_main.cpp - the MPC3D editor: a Windows desktop editor for MPC-2350
// 3D games. The scene view is drawn by the game engine itself (engine.tch on
// pc_render.c), so it looks like the game. Play builds the project natively
// with MSVC and runs it on the PC (no emulation); Deploy builds the .narm for
// the MPC-2350 with NARMCC.
//
// Command line:
//   mpc3d_editor.exe [project.mpc3d]
//   --select NAME            select an object at start
//   --screenshot FILE.bmp    save the editor window after --frames frames, then quit
//   --frames N               (default 10)
//   --build pc|narm|both     generate and build headlessly, print the log, exit
//   --create NAME            create projects\NAME\NAME.mpc3d and exit
//   --pick-test              with --screenshot: pick at each object's center, print results
//   --camera x,y,z,yaw,pitch scene view camera (degrees)
//   --decompose-test         convex decomposition self-test (exit code = failures)
//   --edit-test DIR          editing commands self-test on a new project in DIR
//   --size WxH               window client size

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <commdlg.h>
#include <shellapi.h>
#include <GL/gl.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "imgui.h"
#include "backends/imgui_impl_opengl3.h"
#include "backends/imgui_impl_win32.h"

#include "edit_view.h"
#include "editor.h"
#include "jobs.h"
#include "collision_build.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

static const float kPi = 3.14159265f;
static const float kDeg = kPi / 180.0f;

// ---- Editor state -------------------------------------------------------------

struct EditorCamera {
    float pos[3] = { 0.0f, 3.0f, -8.0f };
    float yaw = 0.0f, pitch = 0.3f;   // Radians
    float fov = 90.0f * kDeg;
};

struct Snapshot {
    std::vector<SceneObject> objects;
    SceneSettings settings;
    int selected;
};

static HWND gWindow;
static HDC gDc;
static std::string gRoot;            // MPC3D_Engine folder
static Project gProject;
static bool gProjectOpen;
static bool gDirty;
static int gSelected = -1;           // Object index; -1 = scene settings
static EditorCamera gCam;
static std::vector<Snapshot> gUndo, gRedo;
static EditorLog gLog;
static JobRunner gJobs;
static void *gGame;                  // Running player process (UI thread only)
static std::atomic<void *> gLaunched{ nullptr };   // Handed over by the build thread
static bool gQuitRequested;
static bool gShowGrid = true;
static bool gShowColliders = false;   // All objects' colliders (the selected one's always show)
static std::string gStatus;
static bool gLogScrollToEnd = true;
static int gDragAxis = -1;
static float gDragStart[3];
static ImVec2 gDragMouse;
static int gHoverAxis = -1;
static char gNewName[64] = "";
static unsigned gViewTriangles, gViewAccepted;
static double gViewGpuMs;
static std::vector<std::string> gScriptNames;
static int gBottomTab;               // Request a bottom tab: 1 log, 2 budget
static std::vector<int> gGroup;      // Other selected objects (Ctrl+click), besides gSelected
static std::vector<float> gDragGroupStart;   // Their positions when an axis drag starts
static std::vector<SceneObject> gClipboard;
// Terrain sculpting: a brush in the scene view on terrain chunk objects.
static bool gSculpt;
static int gBrushMode;               // 0 raise, 1 lower, 2 smooth, 3 flatten
static float gBrushRadius = 3.0f, gBrushStrength = 2.0f;
static float gFlattenHeight;
static bool gSculptStroke;           // A stroke is in progress (one undo step per stroke)
static bool gOpenTerrain, gOpenPrefabSave, gOpenNewScene, gOpenRenameScene;
static void select_only(int i);

// ---- Small helpers ------------------------------------------------------------

static std::string exe_dir() {
    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    std::string p = path;
    return p.substr(0, p.find_last_of("\\/"));
}

static bool file_exists(const std::string &p) { return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

static std::string find_engine_root() {
    std::string dir = exe_dir();
    for (int i = 0; i < 6; ++i) {
        if (file_exists(dir + "\\engine\\engine.tch") && file_exists(dir + "\\build_pc.ps1")) return dir;
        size_t slash = dir.find_last_of("\\/");
        if (slash == std::string::npos) break;
        dir = dir.substr(0, slash);
    }
    return exe_dir();
}

static std::string quote(const std::string &s) { return "\"" + s + "\""; }

static void set_title() {
    std::string t = "MPC3D Editor";
    if (gProjectOpen) {
        t += " - " + gProject.name;
        if (gProject.scenes.size() > 1) t += " (" + gProject.scenes[gProject.scene].name + ")";
        t += gDirty ? " *" : "";
    }
    SetWindowTextA(gWindow, t.c_str());
}

static void mark_dirty() {
    if (!gDirty) { gDirty = true; set_title(); }
}

static void push_undo() {
    gUndo.push_back({ gProject.objects, gProject.settings, gSelected });
    if (gUndo.size() > 200) gUndo.erase(gUndo.begin());
    gRedo.clear();
}

static void restore(std::vector<Snapshot> &from, std::vector<Snapshot> &to) {
    if (from.empty()) return;
    to.push_back({ gProject.objects, gProject.settings, gSelected });
    Snapshot s = from.back();
    from.pop_back();
    gProject.objects = s.objects;
    gProject.settings = s.settings;
    select_only(std::min(s.selected, (int)gProject.objects.size() - 1));
    gDragAxis = -1;
    mark_dirty();
}

// Records undo when an ImGui item becomes active; marks the project changed.
static void track(bool changed) {
    if (ImGui::IsItemActivated()) push_undo();
    if (changed) mark_dirty();
}

static ImVec4 rgb_color(float r, float g, float b) { return ImVec4(r, g, b, 1.0f); }

// ---- Selection ------------------------------------------------------------------

static bool is_selected(int i) {
    return i == gSelected || std::find(gGroup.begin(), gGroup.end(), i) != gGroup.end();
}

// Every selected object, in scene order.
static std::vector<int> selection() {
    std::vector<int> all;
    if (gSelected < 0) return all;
    all = gGroup;
    all.push_back(gSelected);
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end()), all.end());
    return all;
}

static void select_only(int i) {
    gSelected = i;
    gGroup.clear();
}

// Ctrl+click: adds the object to the selection, or takes it out.
static void toggle_select(int i) {
    if (i < 0) return;
    if (is_selected(i)) {
        gGroup.erase(std::remove(gGroup.begin(), gGroup.end(), i), gGroup.end());
        if (i == gSelected) {
            gSelected = gGroup.empty() ? -1 : gGroup.back();
            if (!gGroup.empty()) gGroup.pop_back();
        }
    } else {
        if (gSelected >= 0) gGroup.push_back(gSelected);
        gSelected = i;
    }
}

// ---- Assets on the GPU ----------------------------------------------------------

static void upload_preview(TextureAsset &t) {
    if (t.pixels.empty()) return;
    std::vector<uint8_t> rgba((size_t)t.width * t.height * 4);
    for (size_t i = 0; i < t.pixels.size(); ++i) {
        uint16_t c = t.pixels[i];
        unsigned r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        rgba[i * 4] = (uint8_t)((r << 3) | (r >> 2));
        rgba[i * 4 + 1] = (uint8_t)((g << 2) | (g >> 4));
        rgba[i * 4 + 2] = (uint8_t)((b << 3) | (b >> 2));
        rgba[i * 4 + 3] = (t.keyed && c == kKey565) ? 0 : 255;
    }
    if (!t.preview) glGenTextures(1, (GLuint *)&t.preview);
    glBindTexture(GL_TEXTURE_2D, t.preview);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, t.width, t.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}

static void upload_texture(TextureAsset &t) {
    if (t.pixels.empty()) return;
    if (t.image >= 0) ev_image_update(t.image, t.pixels.data(), t.width, t.height);
    else t.image = ev_image_create(t.pixels.data(), t.width, t.height);
    if (t.image < 0) gLog.add(LogWarning, "Scene view: no room for texture '" + t.name + "' (64 images)");
    upload_preview(t);
}

static void release_assets() {
    for (auto &t : gProject.textures)
        if (t.preview) glDeleteTextures(1, (GLuint *)&t.preview);
    ev_images_reset();
}

// ---- Project ------------------------------------------------------------------

static void refresh_scripts() { gScriptNames = gProjectOpen ? project_scripts(gProject) : std::vector<std::string>(); }

static void after_load() {
    gProjectOpen = true;
    gDirty = false;
    select_only(-1);
    gUndo.clear();
    gRedo.clear();
    for (auto &t : gProject.textures) {
        if (!t.error.empty()) gLog.add(LogError, "Texture '" + t.name + "': " + t.error);
        upload_texture(t);
    }
    ev_images_preload();   // As the generated game does before its first frame
    for (auto &m : gProject.meshes)
        if (!m.error.empty()) gLog.add(LogError, "Mesh '" + m.name + "': " + m.error);
    const SceneSettings &s = gProject.settings;
    gCam.pos[0] = s.player_pos[0]; gCam.pos[1] = s.player_pos[1] + 1.0f; gCam.pos[2] = s.player_pos[2] - 2.0f;
    gCam.yaw = s.player_yaw * kDeg;
    gCam.pitch = s.player_pitch * kDeg + 0.1f;
    refresh_scripts();
    set_title();
}

static bool open_project(const std::string &path) {
    std::string error;
    Project loaded;
    if (!project_load(loaded, path, error)) {
        gLog.add(LogError, error);
        return false;
    }
    release_assets();
    gProject = std::move(loaded);
    after_load();
    gLog.add(LogInfo, "Opened " + gProject.path);
    return true;
}

static bool save_project() {
    if (!gProjectOpen) return false;
    std::string error;
    if (!project_save(gProject, error)) {
        gLog.add(LogError, error);
        return false;
    }
    gDirty = false;
    set_title();
    gStatus = "Saved " + gProject.path;
    return true;
}

static bool create_project(const std::string &name) {
    std::string id = make_identifier(name);
    std::string dir = gRoot + "\\projects\\" + id;
    std::string path = dir + "\\" + id + ".mpc3d";
    if (file_exists(path)) {
        gLog.add(LogError, "A project named " + id + " already exists: " + path);
        return false;
    }
    CreateDirectoryA((gRoot + "\\projects").c_str(), nullptr);
    std::string error;
    Project fresh;
    if (!project_create(fresh, path, error)) {
        gLog.add(LogError, error);
        return false;
    }
    release_assets();
    gProject = std::move(fresh);
    after_load();
    gLog.add(LogGood, "Created " + path);
    return true;
}

static std::string open_file_dialog(const char *filter, const char *title) {
    char file[MAX_PATH] = "";
    OPENFILENAMEA ofn = {};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = gWindow;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameA(&ofn) ? std::string(file) : std::string();
}

// Copies an imported file into the project's `sub` folder; returns its
// project-relative path.
static std::string bring_into_project(const std::string &file, const char *sub) {
    std::string rel = relative_path(gProject.dir, file);
    if (rel != file) return rel;   // Already inside the project
    std::string name = file.substr(file.find_last_of("\\/") + 1);
    std::string folder = gProject.dir + "\\" + sub;
    CreateDirectoryA(folder.c_str(), nullptr);
    std::string dest = folder + "\\" + name;
    if (!CopyFileA(file.c_str(), dest.c_str(), FALSE)) {
        gLog.add(LogError, "Cannot copy " + file + " into the project");
        return std::string();
    }
    return std::string(sub) + "\\" + name;
}

static std::string stem(const std::string &path) {
    std::string name = path.substr(path.find_last_of("\\/") + 1);
    return name.substr(0, name.find_last_of('.'));
}

static void import_texture() {
    std::string file = open_file_dialog("Images (*.png;*.bmp;*.jpg;*.gif;*.tif)\0*.png;*.bmp;*.jpg;*.jpeg;*.gif;*.tif;*.tiff\0All files\0*.*\0",
                                        "Import texture");
    if (file.empty()) return;
    std::string rel = bring_into_project(file, "textures");
    if (rel.empty()) return;
    TextureAsset t;
    t.name = unique_asset_name(gProject, stem(file));
    t.source = rel;
    if (!texture_load(t, gProject.dir)) {
        gLog.add(LogError, "Import failed: " + t.error);
        return;
    }
    gProject.textures.push_back(t);
    upload_texture(gProject.textures.back());
    mark_dirty();
    gLog.add(LogGood, "Imported texture '" + t.name + "' (" + std::to_string(t.width) + "x" + std::to_string(t.height) +
                      (t.keyed ? ", transparent texels" : "") + ")");
    if (!is_pow2(t.width) || !is_pow2(t.height))
        gLog.add(LogWarning, "'" + t.name + "' is not a power-of-two size: it cannot repeat (tile) on the GPU");
}

static void import_mesh() {
    std::string file = open_file_dialog("Wavefront OBJ (*.obj)\0*.obj\0All files\0*.*\0", "Import mesh");
    if (file.empty()) return;
    std::string rel = bring_into_project(file, "meshes");
    if (rel.empty()) return;
    MeshAsset m;
    m.name = unique_asset_name(gProject, stem(file));
    m.source = rel;
    if (!mesh_load(m, gProject.dir)) {
        gLog.add(LogError, "Import failed: " + m.error);
        return;
    }
    gProject.meshes.push_back(m);
    mark_dirty();
    gLog.add(LogGood, "Imported mesh '" + m.name + "' (" + std::to_string(m.vertex_count()) + " vertices, " +
                      std::to_string(m.triangle_count()) + " triangles)");
    if (m.vertex_count() > kMaxMeshVertices)
        gLog.add(LogWarning, "'" + m.name + "' has more than " + std::to_string(kMaxMeshVertices) +
                             " vertices: the engine will not draw it");
}

static void add_builtin_asset(bool texture, const std::string &kind) {
    std::string source = "builtin:" + kind;
    if (texture) {
        TextureAsset t;
        t.name = unique_asset_name(gProject, kind);
        t.source = source;
        texture_load(t, gProject.dir);
        gProject.textures.push_back(t);
        upload_texture(gProject.textures.back());
    } else {
        MeshAsset m;
        m.name = unique_asset_name(gProject, kind);
        m.source = source;
        mesh_load(m, gProject.dir);
        gProject.meshes.push_back(m);
    }
    mark_dirty();
}

// ---- Scene math -----------------------------------------------------------------

static void object_matrix(const SceneObject &o, float *m) {
    ev_matrix(m, o.pos[0], o.pos[1], o.pos[2], o.rot[0] * kDeg, o.rot[1] * kDeg, o.rot[2] * kDeg,
              o.scale[0], o.scale[1], o.scale[2]);
}

static void transform_point(const float *m, const float *p, float *out) {
    for (int r = 0; r < 3; ++r) out[r] = m[r * 4] * p[0] + m[r * 4 + 1] * p[1] + m[r * 4 + 2] * p[2] + m[r * 4 + 3];
}

static bool invert3(const float *m, float *inv) {
    // m is the 3x3 part of a row-major 3x4 matrix.
    float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (std::fabs(det) < 1e-12f) return false;
    float k = 1.0f / det;
    inv[0] = (e * i - f * h) * k; inv[1] = (c * h - b * i) * k; inv[2] = (b * f - c * e) * k;
    inv[3] = (f * g - d * i) * k; inv[4] = (a * i - c * g) * k; inv[5] = (c * d - a * f) * k;
    inv[6] = (d * h - e * g) * k; inv[7] = (b * g - a * h) * k; inv[8] = (a * e - b * d) * k;
    return true;
}

// Nearest object under the screen pixel (sx, sy), or -1.
static int pick_object(float sx, float sy, float *hitDistance = nullptr, bool terrainOnly = false) {
    float origin[3], dir[3];
    ev_ray(sx, sy, origin, dir);
    int best = -1;
    float bestT = 1e30f;
    for (size_t k = 0; k < gProject.objects.size(); ++k) {
        const SceneObject &o = gProject.objects[k];
        MeshAsset *mesh = gProject.find_mesh(o.mesh);
        if (!o.visible || !mesh || mesh->indices.empty()) continue;
        if (terrainOnly && mesh->source.rfind("terrain:", 0) != 0) continue;
        float m[12], inv[9];
        object_matrix(o, m);
        if (!invert3(m, inv)) continue;
        float rel[3] = { origin[0] - m[3], origin[1] - m[7], origin[2] - m[11] };
        float lo[3], ld[3];
        for (int r = 0; r < 3; ++r) {
            lo[r] = inv[r * 3] * rel[0] + inv[r * 3 + 1] * rel[1] + inv[r * 3 + 2] * rel[2];
            ld[r] = inv[r * 3] * dir[0] + inv[r * 3 + 1] * dir[1] + inv[r * 3 + 2] * dir[2];
        }
        // Möller-Trumbore against every triangle, both sides.
        const auto &P = mesh->positions;
        for (size_t t = 0; t + 2 < mesh->indices.size(); t += 3) {
            const float *a = &P[mesh->indices[t] * 3], *b = &P[mesh->indices[t + 1] * 3], *c = &P[mesh->indices[t + 2] * 3];
            float e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
            float p[3] = { ld[1] * e2[2] - ld[2] * e2[1], ld[2] * e2[0] - ld[0] * e2[2], ld[0] * e2[1] - ld[1] * e2[0] };
            float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
            if (std::fabs(det) < 1e-9f) continue;
            float inv_det = 1.0f / det;
            float s[3] = { lo[0] - a[0], lo[1] - a[1], lo[2] - a[2] };
            float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv_det;
            if (u < 0.0f || u > 1.0f) continue;
            float q[3] = { s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0] };
            float v = (ld[0] * q[0] + ld[1] * q[1] + ld[2] * q[2]) * inv_det;
            if (v < 0.0f || u + v > 1.0f) continue;
            float hit = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv_det;
            if (hit > 0.01f && hit < bestT) { bestT = hit; best = (int)k; }
        }
    }
    if (hitDistance) *hitDistance = bestT;
    return best;
}

static void camera_forward(float *f) {
    f[0] = std::sin(gCam.yaw) * std::cos(gCam.pitch);
    f[1] = -std::sin(gCam.pitch);
    f[2] = std::cos(gCam.yaw) * std::cos(gCam.pitch);
}

static void focus_point(float *out) {
    float f[3];
    camera_forward(f);
    for (int i = 0; i < 3; ++i) out[i] = std::round((gCam.pos[i] + f[i] * 5.0f) * 2.0f) / 2.0f;
}

static void focus_selected() {
    if (gSelected < 0) return;
    const SceneObject &o = gProject.objects[gSelected];
    float size = std::max({ std::fabs(o.scale[0]), std::fabs(o.scale[1]), std::fabs(o.scale[2]), 0.5f });
    float f[3];
    camera_forward(f);
    float dist = size * 2.2f + 1.0f;
    for (int i = 0; i < 3; ++i) gCam.pos[i] = o.pos[i] - f[i] * dist;
}

// ---- Commands -----------------------------------------------------------------

static void add_object(const std::string &mesh, const std::string &texture) {
    push_undo();
    SceneObject o;
    o.name = unique_object_name(gProject, mesh);
    o.mesh = mesh;
    o.texture = texture;
    float f[3];
    camera_forward(f);
    for (int i = 0; i < 3; ++i) o.pos[i] = std::round((gCam.pos[i] + f[i] * 5.0f) * 2.0f) / 2.0f;
    MeshAsset *m = gProject.find_mesh(mesh);
    o.pos[1] = m ? std::max(0.0f, -m->bmin[1]) : 0.5f;
    gProject.objects.push_back(o);
    select_only((int)gProject.objects.size() - 1);
    mark_dirty();
}

static void delete_selected() {
    std::vector<int> sel = selection();
    if (sel.empty()) return;
    push_undo();
    for (size_t k = sel.size(); k-- > 0;) gProject.objects.erase(gProject.objects.begin() + sel[k]);
    select_only(std::min(sel[0], (int)gProject.objects.size() - 1));
    mark_dirty();
}

// Adds copies of `objects` (unique names), moved by `offset`, and selects them.
static void add_copies(const std::vector<SceneObject> &objects, const float *offset) {
    if (objects.empty()) return;
    push_undo();
    int first = (int)gProject.objects.size();
    for (auto copy : objects) {
        copy.name = unique_object_name(gProject, copy.name);
        for (int i = 0; i < 3; ++i) copy.pos[i] += offset[i];
        gProject.objects.push_back(copy);
    }
    select_only(-1);
    for (int i = first; i < (int)gProject.objects.size(); ++i) toggle_select(i);
    mark_dirty();
}

static std::vector<SceneObject> selected_objects() {
    std::vector<SceneObject> out;
    for (int i : selection()) out.push_back(gProject.objects[i]);
    return out;
}

static void duplicate_selected() {
    float offset[3] = { 1.0f, 0.0f, 0.0f };
    add_copies(selected_objects(), offset);
}

static void copy_selected() {
    gClipboard = selected_objects();
    if (!gClipboard.empty()) gStatus = "Copied " + std::to_string(gClipboard.size()) + " object(s)";
}

// Pastes at the same positions (so a group copied from another scene keeps its layout).
static void paste_clipboard() {
    float none[3] = { 0, 0, 0 };
    add_copies(gClipboard, none);
}

// The point 5 units in front of the scene camera, snapped to 0.5.
static void focus_point(float *out);

// Inserts a prefab with its center at the focus point (y kept).
static void insert_prefab(const std::string &name) {
    std::vector<SceneObject> objects;
    std::string error;
    if (!prefab_load(gProject, name, objects, error)) { gLog.add(LogError, error); return; }
    if (objects.empty()) return;
    float center[3] = { 0, 0, 0 }, at[3];
    for (auto &o : objects) for (int i = 0; i < 3; ++i) center[i] += o.pos[i] / (float)objects.size();
    focus_point(at);
    float offset[3] = { at[0] - center[0], 0.0f, at[2] - center[2] };
    add_copies(objects, offset);
    gLog.add(LogGood, "Inserted prefab '" + name + "' (" + std::to_string(objects.size()) + " objects)");
}

static void switch_scene(int index) {
    if (index == gProject.scene || index < 0 || index >= (int)gProject.scenes.size()) return;
    project_switch_scene(gProject, index);
    select_only(-1);
    gUndo.clear();
    gRedo.clear();
    gDragAxis = -1;
    gStatus = "Editing scene '" + gProject.scenes[index].name + "'";
}

// The terrain a chunk object belongs to (its mesh's source "terrain:<name>:cx:cz").
static TerrainAsset *object_terrain(const SceneObject &o, int *cx = nullptr, int *cz = nullptr) {
    MeshAsset *m = gProject.find_mesh(o.mesh);
    if (!m || m->source.rfind("terrain:", 0) != 0) return nullptr;
    std::string rest = m->source.substr(8);
    size_t a = rest.find(':'), b = rest.find(':', a + 1);
    if (a == std::string::npos || b == std::string::npos) return nullptr;
    if (cx) *cx = atoi(rest.substr(a + 1, b - a - 1).c_str());
    if (cz) *cz = atoi(rest.substr(b + 1).c_str());
    return gProject.find_terrain(rest.substr(0, a));
}

// A new terrain: its heights, chunk meshes and one object per chunk (mesh
// collider, smooth shading), centered on the origin.
static void create_terrain(const std::string &wanted, float size, int cells, float height, int seed, const std::string &texture) {
    TerrainAsset t;
    t.name = unique_asset_name(gProject, wanted);
    t.size = std::clamp(size, 4.0f, 2000.0f);
    t.cells = std::clamp(cells, 4, 256);
    t.height = height;
    t.seed = seed;
    terrain_generate(t);
    gProject.terrains.push_back(t);
    TerrainAsset &tt = gProject.terrains.back();
    terrain_build_meshes(gProject, tt);
    push_undo();
    select_only(-1);
    for (int cz = 0; cz < tt.chunks(); ++cz)
        for (int cx = 0; cx < tt.chunks(); ++cx) {
            SceneObject o;
            o.name = unique_object_name(gProject, terrain_chunk_mesh_name(tt, cx, cz));
            o.mesh = terrain_chunk_mesh_name(tt, cx, cz);
            o.texture = texture;
            o.smooth = true;
            o.collider = ColliderMesh;
            o.tiling[0] = o.tiling[1] = 8.0f;
            gProject.objects.push_back(o);
            toggle_select((int)gProject.objects.size() - 1);
        }
    mark_dirty();
    gLog.add(LogGood, "Created terrain '" + tt.name + "': " + std::to_string(tt.chunks() * tt.chunks()) + " chunk objects of " +
                      std::to_string(kTerrainChunk) + "x" + std::to_string(kTerrainChunk) + " cells. Sculpt it with View > Sculpt terrain.");
}

static void open_in_text_editor(const std::string &path) {
    char found[MAX_PATH];
    if (SearchPathA(nullptr, "code.cmd", nullptr, MAX_PATH, found, nullptr))
        ShellExecuteA(nullptr, "open", found, quote(path).c_str(), nullptr, SW_HIDE);
    else
        ShellExecuteA(nullptr, "open", "notepad.exe", quote(path).c_str(), nullptr, SW_SHOWNORMAL);
}

static std::string build_dir() { return gProject.dir + "\\build"; }
static std::string generated_source() { return build_dir() + "\\" + gProject.name + ".tc"; }
static std::string pc_exe() { return build_dir() + "\\pc\\" + gProject.name + ".exe"; }
static std::string pc_data() { return build_dir() + "\\pc\\data"; }
static std::string narm_image() { return build_dir() + "\\" + gProject.name + ".narm"; }
// The folder to copy to the SD card's root: the .narm and its data files.
static std::string sd_folder() { return build_dir() + "\\sd\\" + gProject.name; }

static bool generate() {
    CreateDirectoryA(build_dir().c_str(), nullptr);
    std::string error;
    std::vector<std::string> warnings;
    if (!codegen_write(gProject, generated_source(), error, warnings)) {
        gLog.add(LogError, "Cannot generate the game: " + error);
        return false;
    }
    for (auto &w : warnings) gLog.add(LogWarning, w);
    gLog.add(LogInfo, "Generated " + generated_source());
    return true;
}

static std::string pc_build_command() {
    return "powershell.exe -NoProfile -ExecutionPolicy Bypass -File " + quote(gRoot + "\\build_pc.ps1") +
           " -Source " + quote(generated_source()) + " -Output " + quote(pc_exe()) + " -Include " + quote(gProject.dir);
}

static std::string narm_build_command(std::string &problem) {
    std::string compiler = gRoot + "\\..\\Compiler_For_NARM\\narmcc.exe";
    std::string sdk = gRoot + "\\..\\MPC-2350_Firmware\\sdk";
    if (!file_exists(sdk)) sdk = gRoot + "\\..\\sdk";  // the engine is inside the firmware repository
    if (!file_exists(compiler)) { problem = "NARMCC not found at " + compiler; return std::string(); }
    if (!file_exists(sdk + "\\narm_gpu_draw.tch")) { problem = "Nano GPU draw SDK not found in " + sdk; return std::string(); }
    std::string compilerDir = compiler.substr(0, compiler.find_last_of('\\'));
    return quote(compiler) + " " + quote(generated_source()) + " -I " + quote(gRoot + "\\engine") + " -I " + quote(sdk) +
           " -I " + quote(compilerDir) + " -I " + quote(gProject.dir) + " -O3 --name " + quote(gProject.name) +
           " --stack-bytes 16384 -o " + quote(narm_image());
}

static bool build_narm_now() {
    std::string problem;
    std::string cmd = narm_build_command(problem);
    if (cmd.empty()) { gLog.add(LogError, problem); return false; }
    gLog.add(LogInfo, "Building for the MPC-2350 (NARMCC)...");
    int code = run_command(cmd, gProject.dir, gLog);
    if (code != 0) {
        gLog.add(LogError, "Device build FAILED: NARMCC rejected the game (see above). It will not run on the MPC-2350.");
        return false;
    }
    gLog.add(LogGood, "Device build OK: " + narm_image());
    // Package: the program and its data files in one folder for the SD card.
    std::string folder = sd_folder(), error;
    CreateDirectoryA((build_dir() + "\\sd").c_str(), nullptr);
    CreateDirectoryA(folder.c_str(), nullptr);
    int copied = 0;
    if (!CopyFileA(narm_image().c_str(), (folder + "\\" + gProject.name + ".narm").c_str(), FALSE) ||
        !copy_tree(data_dir(gProject), folder, false, copied, error)) {
        gLog.add(LogError, "Cannot package " + folder + (error.empty() ? "" : ": " + error));
        return false;
    }
    return true;
}

static bool build_pc_now() {
    gLog.add(LogInfo, "Building for Windows (MSVC)...");
    int code = run_command(pc_build_command(), gProject.dir, gLog);
    if (code != 0) {
        gLog.add(LogError, "PC build FAILED (see above).");
        return false;
    }
    return true;
}

static void play() {
    if (!gProjectOpen || gJobs.busy()) return;
    program_stop(gGame);
    gBottomTab = 1;
    if (!generate()) return;
    std::string exe = pc_exe(), dir = gProject.dir, name = gProject.name, data = pc_data(), source = data_dir(gProject);
    gJobs.start("Building", [exe, dir, name, data, source]() {
        if (!build_pc_now()) return;
        // The game's data folder: a copy of the project's, so what the game
        // writes (saves) stays out of the project, as it would on the SD card.
        int copied = 0;
        std::string error;
        if (!copy_tree(source, data, true, copied, error)) gLog.add(LogWarning, "Data folder: " + error);
        void *game = launch_program(quote(exe) + " --data " + quote(data) + " --title " + quote(name + " - PC preview"), dir);
        gLog.add(game ? LogGood : LogError, game ? "Running " + name + " on the PC. Esc quits." : "Cannot start " + exe);
        gLaunched = game;
        // The same source must also compile for the device.
        build_narm_now();
    });
}

static void deploy() {
    if (!gProjectOpen || gJobs.busy()) return;
    gBottomTab = 1;
    if (!generate()) return;
    gJobs.start("Deploying", []() {
        if (build_narm_now())
            gLog.add(LogInfo, "Copy the folder " + sd_folder() + " to the root of the MPC-2350's SD card, then launch /" +
                              gProject.name + "/" + gProject.name + ".narm. Its data files are in the same folder.");
    });
}

// ---- Scene view -----------------------------------------------------------------

// One brush step of the terrain sculpt tool at world point `hit` on chunk
// object `to` of terrain `ter`, for `dt` seconds (gBrushMode, gBrushRadius,
// gBrushStrength, gFlattenHeight). Rebuilds the chunks it touches.
static void sculpt_brush(const SceneObject &to, TerrainAsset &ter_, const float *hit, float dt) {
    TerrainAsset *ter = &ter_;
    // Terrain-local position (chunk objects sit at the terrain's origin).
    float lx = hit[0] - to.pos[0] + 0.5f * ter->size, lz = hit[2] - to.pos[2] + 0.5f * ter->size;
    float cell = ter->cell_size();
    int n = ter->cells + 1;
    int x0 = std::max(0, (int)std::floor((lx - gBrushRadius) / cell)), x1 = std::min(ter->cells, (int)std::ceil((lx + gBrushRadius) / cell));
    int z0 = std::max(0, (int)std::floor((lz - gBrushRadius) / cell)), z1 = std::min(ter->cells, (int)std::ceil((lz + gBrushRadius) / cell));
    std::vector<float> before = ter->heights;
    float rate = gBrushStrength * dt;
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            float dx = (float)x * cell - lx, dz = (float)z * cell - lz;
            float d = std::sqrt(dx * dx + dz * dz) / gBrushRadius;
            if (d >= 1.0f) continue;
            float w = 0.5f + 0.5f * std::cos(d * kPi);   // Soft falloff
            float &hgt = ter->heights[(size_t)z * n + x];
            if (gBrushMode == 0) hgt += rate * w;
            else if (gBrushMode == 1) hgt -= rate * w;
            else {
                float target = gFlattenHeight;
                if (gBrushMode == 2) {
                    float sum = 0;
                    int cnt = 0;
                    for (int k = 0; k < 4; ++k) {
                        int ax = x + (k == 0) - (k == 1), az = z + (k == 2) - (k == 3);
                        if (ax < 0 || az < 0 || ax > ter->cells || az > ter->cells) continue;
                        sum += before[(size_t)az * n + ax];
                        ++cnt;
                    }
                    target = cnt ? sum / cnt : hgt;
                }
                hgt += (target - hgt) * std::min(1.0f, rate * w * 2.0f);
            }
        }
    // Rebuild the chunks the brush touched (and their neighbors' edges).
    int c0x = std::max(0, (x0 - 1) / kTerrainChunk), c1x = std::min(ter->chunks() - 1, (x1 + 1) / kTerrainChunk);
    int c0z = std::max(0, (z0 - 1) / kTerrainChunk), c1z = std::min(ter->chunks() - 1, (z1 + 1) / kTerrainChunk);
    for (int cz = c0z; cz <= c1z; ++cz)
        for (int cx = c0x; cx <= c1x; ++cx) terrain_rebuild_chunk(gProject, *ter, cx, cz);
}

static void draw_scene_view() {
    ImGuiIO &io = ImGui::GetIO();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    avail.y -= ImGui::GetTextLineHeightWithSpacing();
    float w = avail.x, h = avail.x * 0.75f;
    if (h > avail.y) { h = avail.y; w = h / 0.75f; }
    if (w < 64 || h < 48) return;
    ImVec2 origin = ImGui::GetCursorScreenPos();
    origin.x += (avail.x - w) * 0.5f;
    float scale = w / 640.0f;

    ImGui::SetCursorScreenPos(origin);
    ImGui::InvisibleButton("##view", ImVec2(w, h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    bool hovered = ImGui::IsItemHovered();
    bool rightHeld = ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Right);

    // Camera: right mouse looks; with it held, WASD/QE fly (Shift faster); wheel dollies.
    float f[3];
    camera_forward(f);
    float rightV[3] = { std::cos(gCam.yaw), 0.0f, -std::sin(gCam.yaw) };
    if (rightHeld) {
        gCam.yaw += io.MouseDelta.x * 0.005f;
        gCam.pitch = std::clamp(gCam.pitch + io.MouseDelta.y * 0.005f, -1.5f, 1.5f);
        float speed = (ImGui::IsKeyDown(ImGuiKey_LeftShift) ? 18.0f : 6.0f) * io.DeltaTime;
        auto move = [&](const float *v, float s) { for (int i = 0; i < 3; ++i) gCam.pos[i] += v[i] * s; };
        if (ImGui::IsKeyDown(ImGuiKey_W)) move(f, speed);
        if (ImGui::IsKeyDown(ImGuiKey_S)) move(f, -speed);
        if (ImGui::IsKeyDown(ImGuiKey_D)) move(rightV, speed);
        if (ImGui::IsKeyDown(ImGuiKey_A)) move(rightV, -speed);
        if (ImGui::IsKeyDown(ImGuiKey_E)) gCam.pos[1] += speed;
        if (ImGui::IsKeyDown(ImGuiKey_Q)) gCam.pos[1] -= speed;
    }
    if (hovered && io.MouseWheel != 0.0f)
        for (int i = 0; i < 3; ++i) gCam.pos[i] += f[i] * io.MouseWheel * 1.0f;

    // Render the scene with the engine into the 640x480 target.
    const SceneSettings &st = gProject.settings;
    EvCamera cam = { gCam.pos[0], gCam.pos[1], gCam.pos[2], gCam.yaw, gCam.pitch, gCam.fov };
    SceneObject skyObj, topObj;
    skyObj.color[0] = st.sky[0]; skyObj.color[1] = st.sky[1]; skyObj.color[2] = st.sky[2];
    topObj.color[0] = st.sky_top[0]; topObj.color[1] = st.sky_top[1]; topObj.color[2] = st.sky_top[2];
    EvLook look = {};
    look.sky = object_rgb(skyObj);
    look.ambient = st.ambient;
    for (int i = 0; i < 3; ++i) look.light[i] = st.light[i];
    look.fog = st.fog;
    look.fog_start = st.fog_start;
    look.fog_end = st.fog_end;
    look.sky_gradient = st.sky_gradient;
    look.sky_top = object_rgb(topObj);
    ev_begin(&cam, &look);
    for (auto &o : gProject.objects) {
        TextureAsset *t = o.texture.empty() ? nullptr : gProject.find_texture(o.texture);
        if (o.visible && o.billboard) {
            ev_draw_billboard((t && t->image >= 0) ? t->image : -1, o.pos[0], o.pos[1], o.pos[2], o.scale[0], o.scale[1],
                              object_rgb(o), t && t->keyed, o.billboard == 1);
            continue;
        }
        MeshAsset *m = gProject.find_mesh(o.mesh);
        if (!o.visible || !m || m->indices.empty()) continue;
        EvDraw d = {};
        d.positions = m->positions.data();
        d.uvs = m->uvs.data();
        d.vertex_count = m->vertex_count();
        d.indices = m->indices.data();
        d.triangle_count = m->triangle_count();
        d.image = (t && t->image >= 0) ? t->image : -1;
        d.rgb = object_rgb(o);
        d.lit = o.lit;
        d.cull = o.cull;
        d.keyed = t && t->keyed;
        d.addressing = object_addressing(o, m, t);
        d.uv_scale_u = t ? (float)t->width * o.tiling[0] : 1.0f;
        d.uv_scale_v = t ? (float)t->height * o.tiling[1] : 1.0f;
        d.normals = (o.smooth && m->normals.size() == m->positions.size()) ? m->normals.data() : nullptr;
        object_matrix(o, d.model);
        ev_draw(&d);
    }
    ev_end();
    gViewTriangles = ev_triangles();
    gViewAccepted = ev_accepted();
    gViewGpuMs = ev_gpu_ms();

    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddImage((ImTextureID)(intptr_t)ev_texture(), origin, ImVec2(origin.x + w, origin.y + h), ImVec2(0, 1), ImVec2(1, 0));
    dl->PushClipRect(origin, ImVec2(origin.x + w, origin.y + h), true);

    auto to_screen = [&](const float *world, ImVec2 &out) {
        float s[2];
        if (!ev_project(world, s)) return false;
        out = ImVec2(origin.x + s[0] * scale, origin.y + s[1] * scale);
        return true;
    };
    auto line3 = [&](const float *a, const float *b, ImU32 color, float thickness) {
        ImVec2 sa, sb;
        if (to_screen(a, sa) && to_screen(b, sb)) dl->AddLine(sa, sb, color, thickness);
    };

    // Ground grid (y = 0), in short segments so lines behind the camera drop out.
    if (gShowGrid) {
        int cx = (int)std::round(gCam.pos[0]), cz = (int)std::round(gCam.pos[2]);
        for (int k = -20; k <= 20; ++k) {
            ImU32 col = (cx + k == 0 || cz + k == 0) ? IM_COL32(255, 255, 255, 70) : IM_COL32(255, 255, 255, 22);
            for (int s = -20; s < 20; ++s) {
                float a[3] = { (float)(cx + k), 0.0f, (float)(cz + s) }, b[3] = { (float)(cx + k), 0.0f, (float)(cz + s + 1) };
                line3(a, b, col, 1.0f);
                float c[3] = { (float)(cx + s), 0.0f, (float)(cz + k) }, d2[3] = { (float)(cx + s + 1), 0.0f, (float)(cz + k) };
                line3(c, d2, col, 1.0f);
            }
        }
    }

    // Player start marker.
    {
        const float *p = st.player_pos;
        float yaw = st.player_yaw * kDeg;
        float tip[3] = { p[0] + std::sin(yaw) * 0.8f, p[1], p[2] + std::cos(yaw) * 0.8f };
        float foot[3] = { p[0], 0.0f, p[2] };
        line3(foot, p, IM_COL32(120, 255, 120, 200), 2.0f);
        line3(p, tip, IM_COL32(120, 255, 120, 200), 2.0f);
        ImVec2 sp;
        if (to_screen(p, sp)) dl->AddText(ImVec2(sp.x + 4, sp.y - 16), IM_COL32(120, 255, 120, 220), "player");
    }

    // Wireframes in an object's frame (m: rotation and position, no scale).
    auto seg = [&](const float *m, const float *a, const float *b, ImU32 col, float thickness) {
        float wa[3], wb[3];
        transform_point(m, a, wa);
        transform_point(m, b, wb);
        line3(wa, wb, col, thickness);
    };
    auto circle = [&](const float *m, const float *c, float r, int axisA, int axisB, ImU32 col) {
        const int n = 24;
        for (int i = 0; i < n; ++i) {
            float a[3] = { c[0], c[1], c[2] }, b[3] = { c[0], c[1], c[2] };
            float t0 = 2.0f * kPi * i / n, t1 = 2.0f * kPi * (i + 1) / n;
            a[axisA] += r * std::cos(t0); a[axisB] += r * std::sin(t0);
            b[axisA] += r * std::cos(t1); b[axisB] += r * std::sin(t1);
            seg(m, a, b, col, 1.0f);
        }
    };
    auto capsule = [&](const float *m, const float *c, float r, float half, ImU32 col) {
        float top[3] = { c[0], c[1] + half, c[2] }, bottom[3] = { c[0], c[1] - half, c[2] };
        circle(m, top, r, 0, 2, col);
        circle(m, bottom, r, 0, 2, col);
        circle(m, top, r, 0, 1, col); circle(m, bottom, r, 0, 1, col);
        circle(m, top, r, 2, 1, col); circle(m, bottom, r, 2, 1, col);
        for (int i = 0; i < 4; ++i) {
            float a[3] = { top[0], top[1], top[2] }, b[3] = { bottom[0], bottom[1], bottom[2] };
            int axis = i < 2 ? 0 : 2;
            a[axis] += (i & 1) ? r : -r;
            b[axis] += (i & 1) ? r : -r;
            seg(m, a, b, col, 1.0f);
        }
    };

    // The player's body at its start (the eye marker sits gamePlayerEye above the feet).
    if (st.player_collides && st.controller != ControllerNone) {
        float m[12];
        ev_matrix(m, st.player_pos[0], st.player_pos[1] - st.player_eye, st.player_pos[2], 0, 0, 0, 1, 1, 1);
        float r = st.player_radius, c[3] = { 0.0f, 0.5f * st.player_height, 0.0f };
        capsule(m, c, r, std::max(0.0f, 0.5f * st.player_height - r), IM_COL32(120, 255, 120, 110));
    }

    // Colliders as the game gets them: the selected object's, or all.
    static const ImU32 piece[8] = { IM_COL32(255, 120, 80, 220), IM_COL32(80, 200, 255, 220), IM_COL32(255, 220, 60, 220),
                                    IM_COL32(200, 120, 255, 220), IM_COL32(90, 255, 160, 220), IM_COL32(255, 90, 180, 220),
                                    IM_COL32(160, 220, 90, 220), IM_COL32(120, 160, 255, 220) };
    for (size_t oi = 0; oi < gProject.objects.size(); ++oi) {
        const SceneObject &o = gProject.objects[oi];
        bool selected = (int)oi == gSelected;
        if (o.collider == ColliderNone || (!gShowColliders && !selected)) continue;
        std::vector<RuntimeShape> shapes;
        std::string note;
        collider_shapes(gProject, o, shapes, note);
        float m[12];
        ev_matrix(m, o.pos[0], o.pos[1], o.pos[2], o.rot[0] * kDeg, o.rot[1] * kDeg, o.rot[2] * kDeg, 1, 1, 1);
        int lines = 0;
        for (size_t k = 0; k < shapes.size(); ++k) {
            const RuntimeShape &r = shapes[k];
            ImU32 col = o.trigger ? IM_COL32(120, 255, 140, selected ? 230 : 130)
                      : o.collider == ColliderDecomposed ? piece[k % 8]
                      : IM_COL32(80, 220, 255, selected ? 230 : 130);
            if (r.type == 2) {
                float corner[8][3];
                for (int i = 0; i < 8; ++i)
                    for (int a = 0; a < 3; ++a) corner[i][a] = r.c[a] + (((i >> a) & 1) ? r.h[a] : -r.h[a]);
                static const int edges[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 },
                                                  { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
                for (auto &e : edges) seg(m, corner[e[0]], corner[e[1]], col, 1.5f);
            } else if (r.type == 1) {
                circle(m, r.c, r.h[0], 0, 1, col); circle(m, r.c, r.h[0], 0, 2, col); circle(m, r.c, r.h[0], 1, 2, col);
            } else if (r.type == 3) {
                capsule(m, r.c, r.h[0], r.h[1], col);
            } else if (r.type == 4) {
                for (size_t e = 0; e + 1 < r.edges.size(); e += 2)
                    seg(m, &r.verts[r.edges[e] * 3], &r.verts[r.edges[e + 1] * 3], col, 1.5f);
            } else if (r.type == 5) {
                for (size_t t = 0; t + 2 < r.tris.size() && lines < 6000; t += 3, lines += 3)
                    for (int j = 0; j < 3; ++j)
                        seg(m, &r.verts[r.tris[t + j] * 3], &r.verts[r.tris[t + (j + 1) % 3] * 3], col, 1.0f);
            }
        }
    }

    // Other selected objects: their bounds (the gizmo moves them all).
    for (int gi : gGroup) {
        if (gi < 0 || gi >= (int)gProject.objects.size()) continue;
        const SceneObject &go = gProject.objects[gi];
        MeshAsset *gm = gProject.find_mesh(go.mesh);
        if (!gm) continue;
        float mat[12], corner[8][3];
        object_matrix(go, mat);
        for (int i = 0; i < 8; ++i) {
            float local[3] = { (i & 1) ? gm->bmax[0] : gm->bmin[0], (i & 2) ? gm->bmax[1] : gm->bmin[1], (i & 4) ? gm->bmax[2] : gm->bmin[2] };
            transform_point(mat, local, corner[i]);
        }
        static const int edges[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 },
                                          { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
        for (auto &e : edges) line3(corner[e[0]], corner[e[1]], IM_COL32(255, 160, 40, 170), 1.0f);
    }

    // Terrain sculpting: a brush ring on the terrain under the mouse; left
    // drag raises (lower, smooth, flatten by the brush mode).
    if (gSculpt && hovered && !rightHeld) {
        float t = 0, origin3[3], dir3[3];
        float sx = (io.MousePos.x - origin.x) / scale, sy = (io.MousePos.y - origin.y) / scale;
        int hitObj = pick_object(sx, sy, &t, true);
        if (hitObj >= 0) {
            ev_ray(sx, sy, origin3, dir3);
            float hit[3] = { origin3[0] + dir3[0] * t, origin3[1] + dir3[1] * t, origin3[2] + dir3[2] * t };
            const SceneObject &to = gProject.objects[hitObj];
            TerrainAsset *ter = object_terrain(to);
            // The ring.
            for (int i = 0; i < 32; ++i) {
                float a0 = 2.0f * kPi * i / 32, a1 = 2.0f * kPi * (i + 1) / 32;
                float p0[3] = { hit[0] + gBrushRadius * std::cos(a0), hit[1], hit[2] + gBrushRadius * std::sin(a0) };
                float p1[3] = { hit[0] + gBrushRadius * std::cos(a1), hit[1], hit[2] + gBrushRadius * std::sin(a1) };
                line3(p0, p1, IM_COL32(255, 230, 120, 230), 2.0f);
            }
            if (ter && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                if (!gSculptStroke) {
                    push_undo();   // Objects only: heights are not in the undo history
                    gSculptStroke = true;
                    if (gBrushMode == 3) gFlattenHeight = hit[1] - to.pos[1];
                }
                sculpt_brush(to, *ter, hit, io.DeltaTime);
                mark_dirty();
            }
        }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) gSculptStroke = false;

    // Selection: oriented bounds and a move gizmo.
    gHoverAxis = -1;
    if (gSelected >= 0) {
        SceneObject &o = gProject.objects[gSelected];
        MeshAsset *m = gProject.find_mesh(o.mesh);
        float mat[12];
        object_matrix(o, mat);
        if (m) {
            float corner[8][3];
            for (int i = 0; i < 8; ++i) {
                float local[3] = { (i & 1) ? m->bmax[0] : m->bmin[0], (i & 2) ? m->bmax[1] : m->bmin[1], (i & 4) ? m->bmax[2] : m->bmin[2] };
                transform_point(mat, local, corner[i]);
            }
            static const int edges[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 },
                                              { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
            for (auto &e : edges) line3(corner[e[0]], corner[e[1]], IM_COL32(255, 200, 60, 230), 1.5f);
        }
        float dist = std::sqrt((o.pos[0] - gCam.pos[0]) * (o.pos[0] - gCam.pos[0]) + (o.pos[1] - gCam.pos[1]) * (o.pos[1] - gCam.pos[1]) +
                               (o.pos[2] - gCam.pos[2]) * (o.pos[2] - gCam.pos[2]));
        float len = std::max(0.3f, dist * 0.18f);
        ImVec2 center;
        bool centerOk = to_screen(o.pos, center);
        ImVec2 tips[3];
        bool tipOk[3] = { false, false, false };
        for (int a = 0; a < 3; ++a) {
            float tip[3] = { o.pos[0], o.pos[1], o.pos[2] };
            tip[a] += len;
            tipOk[a] = centerOk && to_screen(tip, tips[a]);
        }
        ImVec2 mouse = io.MousePos;
        if (gDragAxis < 0 && hovered && !rightHeld) {
            float bestD = 7.0f;
            for (int a = 0; a < 3; ++a) {
                if (!tipOk[a]) continue;
                ImVec2 d(tips[a].x - center.x, tips[a].y - center.y);
                float l2 = d.x * d.x + d.y * d.y;
                if (l2 < 1.0f) continue;
                float t = std::clamp(((mouse.x - center.x) * d.x + (mouse.y - center.y) * d.y) / l2, 0.0f, 1.0f);
                float px = center.x + d.x * t - mouse.x, py = center.y + d.y * t - mouse.y;
                float dd = std::sqrt(px * px + py * py);
                if (dd < bestD && t > 0.15f) { bestD = dd; gHoverAxis = a; }
            }
        }
        static const ImU32 axisColor[3] = { IM_COL32(240, 70, 70, 255), IM_COL32(90, 220, 90, 255), IM_COL32(80, 140, 255, 255) };
        static const char *axisName[3] = { "X", "Y", "Z" };
        for (int a = 0; a < 3; ++a) {
            if (!tipOk[a]) continue;
            bool hot = a == gHoverAxis || a == gDragAxis;
            ImU32 col = hot ? IM_COL32(255, 240, 80, 255) : axisColor[a];
            dl->AddLine(center, tips[a], col, hot ? 4.0f : 3.0f);
            dl->AddCircleFilled(tips[a], hot ? 6.0f : 5.0f, col);
            dl->AddText(ImVec2(tips[a].x + 6, tips[a].y - 7), col, axisName[a]);
        }

        // Dragging along an axis.
        if (gDragAxis >= 0) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                gDragAxis = -1;
            } else if (tipOk[gDragAxis]) {
                ImVec2 d(tips[gDragAxis].x - center.x, tips[gDragAxis].y - center.y);
                float l = std::sqrt(d.x * d.x + d.y * d.y);
                if (l > 1.0f) {
                    float moved = ((mouse.x - gDragMouse.x) * d.x + (mouse.y - gDragMouse.y) * d.y) / l;
                    float value = gDragStart[gDragAxis] + moved / l * len;
                    if (io.KeyCtrl) value = std::round(value * 4.0f) / 4.0f;   // Ctrl snaps to 0.25
                    o.pos[gDragAxis] = value;
                    // The rest of the selection moves by the same amount.
                    float delta = value - gDragStart[gDragAxis];
                    for (size_t k = 0; k < gGroup.size() && k < gDragGroupStart.size(); ++k)
                        if (gGroup[k] >= 0 && gGroup[k] < (int)gProject.objects.size())
                            gProject.objects[gGroup[k]].pos[gDragAxis] = gDragGroupStart[k] + delta;
                    mark_dirty();
                }
            }
        }
    }

    // Clicks: start an axis drag, or select what is under the mouse.
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !gSculpt) {
        if (gHoverAxis >= 0 && gSelected >= 0) {
            push_undo();
            gDragAxis = gHoverAxis;
            memcpy(gDragStart, gProject.objects[gSelected].pos, sizeof gDragStart);
            gDragGroupStart.clear();
            for (int gi : gGroup) gDragGroupStart.push_back(gProject.objects[gi].pos[gDragAxis]);
            gDragMouse = io.MousePos;
        } else {
            int hit = pick_object((io.MousePos.x - origin.x) / scale, (io.MousePos.y - origin.y) / scale);
            if (io.KeyCtrl) toggle_select(hit);
            else select_only(hit);
        }
    }
    dl->PopClipRect();

    // Overlay text.
    char info[200];
    snprintf(info, sizeof info, "%u triangles drawn (of %u)  -  device GPU ~%.1f ms  -  640x480 as on the MPC-2350",
             gViewAccepted, gViewTriangles, gViewGpuMs);
    dl->AddText(ImVec2(origin.x + 8, origin.y + 6), IM_COL32(255, 255, 255, 200), info);
    EvVram vram;
    ev_vram(&vram);
    snprintf(info, sizeof info, "Texture VRAM %u / %u KB, %u resident  -  evictions %u, GPU waits %u", vram.used / 1024,
             vram.capacity / 1024, vram.resident, vram.total_evictions, vram.total_stalls);
    dl->AddText(ImVec2(origin.x + 8, origin.y + 24), IM_COL32(255, 255, 255, 160), info);
    if (vram.load_bytes || vram.misses) {
        snprintf(info, sizeof info, "This frame: uploaded %u KB%s", vram.load_bytes / 1024, vram.misses ? ", textures missing" : "");
        dl->AddText(ImVec2(origin.x + 8, origin.y + 42), IM_COL32(255, 120, 100, 230), info);
    }
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + h + 2));
    if (gSculpt)
        ImGui::TextColored(rgb_color(1, 0.9f, 0.5f), "Sculpting terrain: left-drag to %s (brush in the inspector)   T: stop sculpting",
                           gBrushMode == 0 ? "raise" : gBrushMode == 1 ? "lower" : gBrushMode == 2 ? "smooth" : "flatten");
    else
        ImGui::TextDisabled("Right-drag: look   Right + WASD/QE: fly   Wheel: dolly   Left: select (Ctrl: add) / drag arrows (Ctrl snaps)   F: focus");
}

// ---- Panels ---------------------------------------------------------------------

static void draw_outliner() {
    if (ImGui::Button("Add object...")) ImGui::OpenPopup("add_object");
    if (ImGui::BeginPopup("add_object")) {
        for (auto &m : gProject.meshes) {
            if (ImGui::MenuItem(m.name.c_str())) {
                std::string tex;
                if (m.name == "cube" && gProject.find_texture("crate")) tex = "crate";
                add_object(m.name, tex);
            }
        }
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(gSelected < 0);
    if (ImGui::Button("Duplicate")) duplicate_selected();
    ImGui::SameLine();
    if (ImGui::Button("Delete")) delete_selected();
    ImGui::EndDisabled();
    // The scene being edited.
    if (!gProject.scenes.empty()) {
        std::string current = gProject.scenes[gProject.scene].name;
        ImGui::SetNextItemWidth(-60.0f);
        if (ImGui::BeginCombo("##scene", ("Scene: " + current).c_str())) {
            for (int i = 0; i < (int)gProject.scenes.size(); ++i)
                if (ImGui::Selectable(gProject.scenes[i].name.c_str(), i == gProject.scene)) switch_scene(i);
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("New##scene")) gOpenNewScene = true;
    }
    ImGui::Separator();
    ImGui::BeginChild("objects");
    if (ImGui::Selectable("Scene settings", gSelected < 0)) select_only(-1);
    for (size_t i = 0; i < gProject.objects.size(); ++i) {
        const SceneObject &o = gProject.objects[i];
        ImGui::PushID((int)i);
        std::string label = o.name;
        if (o.is_template) label += "  (template)";
        if (!o.visible) label += "  (hidden)";
        if (!o.script.empty()) label += "  [" + o.script + "]";
        if (ImGui::Selectable(label.c_str(), is_selected((int)i))) {
            if (ImGui::GetIO().KeyCtrl) toggle_select((int)i);
            else select_only((int)i);
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) focus_selected();
        ImGui::PopID();
    }
    ImGui::EndChild();
}

// A combo over names. On a new choice, records undo first, then assigns it.
static void combo_names(const char *label, std::string &value, const std::vector<std::string> &names, const char *none) {
    std::string preview = value.empty() ? (none ? none : "") : value;
    if (ImGui::BeginCombo(label, preview.c_str())) {
        std::string chosen = value;
        bool picked = false;
        if (none && ImGui::Selectable(none, value.empty())) { chosen.clear(); picked = true; }
        for (auto &n : names)
            if (ImGui::Selectable(n.c_str(), n == value)) { chosen = n; picked = true; }
        if (picked && chosen != value) {
            push_undo();
            value = chosen;
            mark_dirty();
        }
        ImGui::EndCombo();
    }
}

static void draw_scene_settings() {
    SceneSettings &s = gProject.settings;
    ImGui::SeparatorText("World");
    track(ImGui::ColorEdit3("Sky", s.sky));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The clear color; also the fog color and the gradient's horizon");
    track(ImGui::Checkbox("Sky gradient", &s.sky_gradient));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Bands from the sky color at the horizon up to the top color.\nCosts GPU time for every sky pixel.");
    if (s.sky_gradient) track(ImGui::ColorEdit3("Sky top", s.sky_top));
    track(ImGui::Checkbox("Distance fog", &s.fog));
    if (s.fog) {
        track(ImGui::DragFloat("Fog start", &s.fog_start, 0.1f, 0.0f, 1000.0f));
        track(ImGui::DragFloat("Fog end", &s.fog_end, 0.1f, 0.1f, 1000.0f));
        if (s.fog_end <= s.fog_start) s.fog_end = s.fog_start + 0.1f;
        ImGui::TextDisabled("Past the fog end nothing is drawn (faster).");
    }
    track(ImGui::SliderFloat("Ambient light", &s.ambient, 0.0f, 1.0f));
    track(ImGui::DragFloat3("Light direction", s.light, 0.02f, -1.0f, 1.0f));
    ImGui::SeparatorText("Player");
    track(ImGui::DragFloat3("Start position", s.player_pos, 0.05f));
    track(ImGui::DragFloat("Start yaw", &s.player_yaw, 0.5f, -360.0f, 360.0f, "%.1f deg"));
    track(ImGui::DragFloat("Start pitch", &s.player_pitch, 0.5f, -80.0f, 80.0f, "%.1f deg"));
    track(ImGui::SliderFloat("Field of view", &s.fov, 40.0f, 120.0f, "%.0f deg"));
    const char *controllers[] = { "None (fixed camera)", "Fly (WASD, Q/E, arrows)", "Walk (WASD, arrows)",
                                  "Third person (walk, camera behind)", "Camera path (flythrough)" };
    track(ImGui::Combo("Controller", &s.controller, controllers, ControllerCount));
    if (s.controller == ControllerThird) {
        track(ImGui::DragFloat("Camera distance", &s.third_distance, 0.05f, 0.5f, 50.0f));
        track(ImGui::DragFloat("Camera target height", &s.third_height, 0.02f, 0.0f, 10.0f));
        std::vector<std::string> names;
        for (auto &o : gProject.objects) names.push_back(o.name);
        combo_names("Avatar object", s.avatar, names, "(none)");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Placed at the player and turned toward its movement. Give it no collider.");
    } else if (s.controller == ControllerPath) {
        int keys = 0;
        for (auto &o : gProject.objects) if (o.behaviour == BehaviourCameraKey) ++keys;
        ImGui::TextDisabled("%d camera key objects (Behaviour: Camera key) form the path.", keys);
        track(ImGui::Checkbox("Loop", &s.path_loop));
        if (!s.path_loop) {
            const char *then[] = { "None (stay)", "Fly", "Walk", "Third person" };
            track(ImGui::Combo("Then", &s.path_then, then, 4));
        }
    }
    track(ImGui::DragFloat("Move speed", &s.move_speed, 0.05f, 0.1f, 50.0f));
    track(ImGui::Checkbox("Mouse look", &s.mouse_look));
    ImGui::SeparatorText("Player body");
    track(ImGui::Checkbox("Collide with the scene", &s.player_collides));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Off: a free camera that passes through everything");
    ImGui::BeginDisabled(!s.player_collides);
    track(ImGui::DragFloat("Height", &s.player_height, 0.01f, 0.2f, 10.0f));
    track(ImGui::DragFloat("Radius", &s.player_radius, 0.01f, 0.05f, 3.0f));
    track(ImGui::DragFloat("Eye height", &s.player_eye, 0.01f, 0.0f, 10.0f));
    track(ImGui::DragFloat("Jump speed", &s.jump_speed, 0.05f, 0.0f, 50.0f));
    track(ImGui::DragFloat("Gravity", &s.gravity, 0.1f, 0.0f, 100.0f));
    track(ImGui::SliderFloat("Max slope", &s.max_slope, 5.0f, 85.0f, "%.0f deg"));
    track(ImGui::DragFloat("Step height", &s.step_height, 0.01f, 0.0f, 2.0f));
    ImGui::EndDisabled();
    ImGui::TextDisabled("Walk: gravity, slopes, steps, Space jumps. Fly: slides along walls.");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The player turns with the mouse (pointer hidden). Needs a mouse on the MPC-2350.");
    track(ImGui::Checkbox("Show FPS and triangle count", &s.show_fps));
    if (ImGui::Button("Set start from scene view")) {
        push_undo();
        for (int i = 0; i < 3; ++i) s.player_pos[i] = gCam.pos[i];
        s.player_yaw = gCam.yaw / kDeg;
        s.player_pitch = gCam.pitch / kDeg;
        mark_dirty();
    }
    ImGui::SameLine();
    if (ImGui::Button("View from start")) {
        for (int i = 0; i < 3; ++i) gCam.pos[i] = s.player_pos[i];
        gCam.yaw = s.player_yaw * kDeg;
        gCam.pitch = s.player_pitch * kDeg;
        gCam.fov = s.fov * kDeg;
    }
}

static void draw_brush() {
    ImGui::SeparatorText("Terrain brush");
    const char *modes[] = { "Raise", "Lower", "Smooth", "Flatten" };
    ImGui::Combo("Mode", &gBrushMode, modes, 4);
    ImGui::SliderFloat("Radius", &gBrushRadius, 0.5f, 30.0f);
    ImGui::SliderFloat("Strength", &gBrushStrength, 0.1f, 20.0f);
    ImGui::TextDisabled("Left-drag on a terrain in the scene view. T or View > Sculpt terrain stops.");
    if (ImGui::Button("Stop sculpting")) gSculpt = false;
}

static void draw_inspector() {
    if (!gProjectOpen) return;
    if (gSculpt) draw_brush();
    if (gSelected < 0 || gSelected >= (int)gProject.objects.size()) {
        draw_scene_settings();
        return;
    }
    if (!gGroup.empty()) {
        ImGui::TextColored(rgb_color(1, 0.8f, 0.4f), "%d objects selected (Ctrl+click to change)", (int)selection().size());
        ImGui::TextDisabled("Move arrows, Duplicate, Delete, Copy and Save as prefab act on all;\nthe fields below edit '%s'.",
                            gProject.objects[gSelected].name.c_str());
        ImGui::Separator();
    }
    SceneObject &o = gProject.objects[gSelected];
    ImGui::PushID(gSelected);

    static char nameBuf[64];
    static int nameFor = -2;
    if (nameFor != gSelected || !ImGui::IsAnyItemActive()) {
        snprintf(nameBuf, sizeof nameBuf, "%s", o.name.c_str());
        nameFor = gSelected;
    }
    ImGui::InputText("Name", nameBuf, sizeof nameBuf);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        std::string wanted = make_identifier(nameBuf);
        if (wanted != o.name) {
            push_undo();
            o.name = gProject.find_object(wanted) < 0 ? wanted : unique_object_name(gProject, wanted);
            mark_dirty();
        }
    }
    track(ImGui::Checkbox("Visible", &o.visible));

    ImGui::SeparatorText("Transform");
    track(ImGui::DragFloat3("Position", o.pos, 0.05f));
    track(ImGui::DragFloat3("Rotation", o.rot, 0.5f, -360.0f, 360.0f, "%.1f"));
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Yaw, pitch, roll in degrees");
    track(ImGui::DragFloat3("Scale", o.scale, 0.02f, 0.001f, 1000.0f));

    ImGui::SeparatorText("Look");
    std::vector<std::string> meshNames, texNames;
    for (auto &m : gProject.meshes) meshNames.push_back(m.name);
    for (auto &t : gProject.textures) texNames.push_back(t.name);
    combo_names("Mesh", o.mesh, meshNames, nullptr);
    combo_names("Texture", o.texture, texNames, "(none)");
    track(ImGui::ColorEdit3(o.texture.empty() ? "Color" : "Tint", o.color));
    if (!o.texture.empty()) {
        track(ImGui::DragFloat2("Tiling", o.tiling, 0.05f, 0.01f, 256.0f));
        TextureAsset *t = gProject.find_texture(o.texture);
        if (t && needs_repeat(o, gProject.find_mesh(o.mesh)) && (!is_pow2(t->width) || !is_pow2(t->height)))
            ImGui::TextColored(rgb_color(1, 0.75f, 0.3f), "Tiling needs a power-of-two texture size");
    }
    track(ImGui::Checkbox("Lit", &o.lit));
    ImGui::SameLine();
    track(ImGui::Checkbox("Hide back faces", &o.cull));
    ImGui::BeginDisabled(!o.lit);
    track(ImGui::Checkbox("Smooth shading", &o.smooth));
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Lights each vertex from the mesh's normals (hard edges stay hard)");
    const char *billboards[] = { "Mesh", "Billboard, upright", "Billboard, facing camera" };
    track(ImGui::Combo("Draw as", &o.billboard, billboards, 3));
    if (o.billboard && ImGui::IsItemHovered())
        ImGui::SetTooltip("A quad of the texture, scale X by Y, always facing the camera.\nUpright stands on the position (trees).");
    track(ImGui::Checkbox("Template (spawned by scripts)", &o.is_template));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Not in the game itself. A script makes copies:\n  game_spawn(game_find(\"%s\"), x, y, z)\nand removes them with game_destroy(object).", o.name.c_str());

    ImGui::SeparatorText("Collision");
    int previousCollider = o.collider;
    track(ImGui::Combo("Collider", &o.collider, kColliderNames, ColliderTypeCount));
    if (o.collider != previousCollider && o.collider == ColliderMesh && (!o.script.empty() || o.behaviour != BehaviourNone))
        gLog.add(LogInfo, "'" + o.name + "' moves: a triangle-mesh collider moves with it (the player rides it), but "
                          "game_move() on this object ignores its own mesh");
    if (o.collider != ColliderNone) {
        if (ImGui::RadioButton("Solid", !o.trigger) && o.trigger) { push_undo(); o.trigger = false; mark_dirty(); }
        ImGui::SameLine();
        if (ImGui::RadioButton("Trigger", o.trigger) && !o.trigger) { push_undo(); o.trigger = true; mark_dirty(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Blocks nothing; calls the script's _touch / _untouch");
        MeshAsset *mesh = gProject.find_mesh(o.mesh);
        if (o.collider == ColliderBox || o.collider == ColliderSphere || o.collider == ColliderCapsule) {
            bool wasAuto = o.collider_auto;
            track(ImGui::Checkbox("Fit to mesh", &o.collider_auto));
            if (wasAuto && !o.collider_auto && mesh) {
                // Start the manual values from the fitted ones.
                for (int k = 0; k < 3; ++k) {
                    o.col_center[k] = 0.5f * (mesh->bmin[k] + mesh->bmax[k]);
                    o.col_size[k] = mesh->bmax[k] - mesh->bmin[k];
                }
                if (o.collider == ColliderSphere) o.col_size[0] = 0.5f * std::max({ o.col_size[0], o.col_size[1], o.col_size[2] });
                if (o.collider == ColliderCapsule) {
                    float height = o.col_size[1];
                    o.col_size[0] = 0.5f * std::max(o.col_size[0], o.col_size[2]);
                    o.col_size[1] = height;
                }
            }
            if (!o.collider_auto) {
                track(ImGui::DragFloat3("Center", o.col_center, 0.01f));
                if (o.collider == ColliderBox) track(ImGui::DragFloat3("Size", o.col_size, 0.01f, 0.001f, 1000.0f));
                else track(ImGui::DragFloat("Radius", &o.col_size[0], 0.01f, 0.001f, 1000.0f));
                if (o.collider == ColliderCapsule) track(ImGui::DragFloat("Height", &o.col_size[1], 0.01f, 0.001f, 1000.0f));
                ImGui::TextDisabled("In the mesh's units; the object's scale applies.");
            }
        } else if (o.collider == ColliderHull) {
            track(ImGui::SliderInt("Max vertices", &o.hull_verts, 4, 64));
        } else if (o.collider == ColliderMesh) {
            std::vector<std::string> meshNames;
            for (auto &m : gProject.meshes) meshNames.push_back(m.name);
            combo_names("Collision mesh", o.col_mesh, meshNames, "(the object's mesh)");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("A simpler mesh to collide with (for example a low-poly version)");
        } else if (o.collider == ColliderDecomposed) {
            // Steppers, not sliders: each change recomputes the decomposition.
            track(ImGui::InputInt("Resolution", &o.decomp_resolution, 4));
            o.decomp_resolution = std::clamp(o.decomp_resolution, 8, 96);
            track(ImGui::InputInt("Max pieces", &o.decomp_pieces, 1));
            o.decomp_pieces = std::clamp(o.decomp_pieces, 1, 64);
            track(ImGui::InputInt("Max vertices / piece", &o.hull_verts, 2));
            o.hull_verts = std::clamp(o.hull_verts, 4, 64);
            track(ImGui::InputFloat("Concavity", &o.decomp_concavity, 0.005f, 0.02f, "%.3f"));
            o.decomp_concavity = std::clamp(o.decomp_concavity, 0.0005f, 0.5f);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Lower = more accurate (more pieces): how far a piece's hull may exceed its volume,\n"
                                  "as a fraction of the mesh's volume");
            if (mesh) {
                DecomposeParams params;
                params.resolution = o.decomp_resolution;
                params.max_pieces = o.decomp_pieces;
                params.max_verts = o.hull_verts;
                params.concavity = o.decomp_concavity;
                const DecomposeResult &d = decompose(*mesh, params);
                int verts = 0;
                for (auto &h : d.pieces) verts += h.vertex_count();
                ImGui::TextDisabled("%d pieces, %d vertices; hulls cover %.0f%% of the mesh volume (%.0f ms)",
                                    (int)d.pieces.size(), verts, d.mesh_volume > 0 ? 100.0 * d.hull_volume / d.mesh_volume : 0.0,
                                    d.milliseconds);
            }
        }
        std::vector<RuntimeShape> shapes;
        std::string note;
        collider_shapes(gProject, o, shapes, note);
        if (!note.empty()) ImGui::TextColored(rgb_color(1, 0.75f, 0.3f), "%s", note.c_str());
    }

    ImGui::SeparatorText("Behaviour");
    const char *behaviours[] = { "None", "Spin", "Bob up and down", "Particle emitter", "Camera key" };
    ImGui::BeginDisabled(!o.script.empty());
    int previousBehaviour = o.behaviour;
    track(ImGui::Combo("Built-in", &o.behaviour, behaviours, BehaviourCount));
    if (o.behaviour != previousBehaviour && o.behaviour == BehaviourParticles && o.params[0] == 0.0f) {
        o.params[0] = 30.0f; o.params[1] = 4.0f; o.params[2] = 1.2f; o.params[3] = 6.0f;
        o.scale[0] = 0.2f;
    }
    if (o.behaviour != previousBehaviour && o.behaviour == BehaviourCameraKey && o.params[1] == 0.0f) {
        int keys = 0;
        for (auto &k : gProject.objects) if (k.behaviour == BehaviourCameraKey && &k != &o) ++keys;
        o.params[0] = (float)keys;
        o.params[1] = 2.0f;
    }
    if (o.behaviour == BehaviourSpin) {
        track(ImGui::DragFloat3("Speed (deg/s)", o.params, 1.0f, -1000.0f, 1000.0f));
    } else if (o.behaviour == BehaviourBob) {
        track(ImGui::DragFloat("Height", &o.params[0], 0.01f, 0.0f, 100.0f));
        track(ImGui::DragFloat("Speed (deg/s)", &o.params[1], 1.0f, 0.0f, 2000.0f));
    } else if (o.behaviour == BehaviourParticles) {
        track(ImGui::DragFloat("Particles / s", &o.params[0], 0.5f, 0.0f, 500.0f));
        track(ImGui::DragFloat("Speed", &o.params[1], 0.05f, 0.0f, 100.0f));
        track(ImGui::DragFloat("Life (s)", &o.params[2], 0.01f, 0.05f, 30.0f));
        track(ImGui::DragFloat("Gravity", &o.params[3], 0.1f, -50.0f, 50.0f));
        ImGui::TextDisabled("Texture (color-keyed: round sparks), color and scale X (size)\nset the look; they leave along the object's up axis.");
    } else if (o.behaviour == BehaviourCameraKey) {
        track(ImGui::DragFloat("Order", &o.params[0], 0.05f, 0.0f, 1000.0f, "%.0f"));
        track(ImGui::DragFloat("Seconds to next", &o.params[1], 0.05f, 0.05f, 600.0f));
        ImGui::TextDisabled("Position and yaw/pitch (rotation) set the view.\nThe controller 'Camera path' plays the keys.");
        if (ImGui::Button("Set from scene view")) {
            push_undo();
            for (int i = 0; i < 3; ++i) o.pos[i] = gCam.pos[i];
            o.rot[0] = gCam.yaw / kDeg;
            o.rot[1] = gCam.pitch / kDeg;
            o.rot[2] = 0.0f;
            mark_dirty();
        }
    }
    ImGui::EndDisabled();

    if (ImGui::IsWindowAppearing()) refresh_scripts();
    combo_names("Script", o.script, gScriptNames, "(none)");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Scripts are the .tc files in the project's scripts folder");
    if (ImGui::Button("New script...")) {
        snprintf(gNewName, sizeof gNewName, "%s_script", o.name.c_str());
        ImGui::OpenPopup("new_script");
    }
    if (!o.script.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Edit script")) open_in_text_editor(script_path(gProject, o.script));
        unsigned fns = script_functions(gProject, o.script);
        ImGui::TextDisabled("Defines:%s%s%s%s", (fns & 1) ? " start" : "", (fns & 2) ? " update" : "",
                            (fns & 4) ? " draw" : "", fns ? "" : " nothing yet");
        ImGui::TextDisabled("A script replaces the built-in behaviour.");
    }
    if (ImGui::BeginPopup("new_script")) {
        ImGui::Text("Script name (scripts\\<name>.tc):");
        ImGui::InputText("##scriptname", gNewName, sizeof gNewName);
        if (ImGui::Button("Create and edit")) {
            std::string name = make_identifier(gNewName), error;
            if (script_create(gProject, name, error)) {
                push_undo();
                o.script = name;
                mark_dirty();
                refresh_scripts();
                open_in_text_editor(script_path(gProject, name));
            } else {
                gLog.add(LogError, error);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
}

static void draw_assets() {
    if (ImGui::BeginTabBar("assets")) {
        if (ImGui::BeginTabItem("Textures")) {
            if (ImGui::Button("Import image...")) import_texture();
            ImGui::SameLine();
            if (ImGui::Button("Built-in...")) ImGui::OpenPopup("builtin_tex");
            if (ImGui::BeginPopup("builtin_tex")) {
                for (auto &k : builtin_textures()) if (ImGui::MenuItem(k.c_str())) add_builtin_asset(true, k);
                ImGui::EndPopup();
            }
            ImGui::BeginChild("texlist");
            for (auto &t : gProject.textures) {
                ImGui::PushID(t.name.c_str());
                if (t.preview) ImGui::Image((ImTextureID)(intptr_t)t.preview, ImVec2(32, 32));
                else ImGui::Dummy(ImVec2(32, 32));
                ImGui::SameLine();
                ImGui::BeginGroup();
                ImGui::Text("%s", t.name.c_str());
                if (!t.error.empty()) ImGui::TextColored(rgb_color(1, 0.4f, 0.4f), "%s", t.error.c_str());
                else ImGui::TextDisabled("%dx%d, %d KB%s%s", t.width, t.height, t.width * t.height * 2 / 1024,
                                         t.keyed ? ", transparent" : "", (is_pow2(t.width) && is_pow2(t.height)) ? "" : ", no tiling");
                ImGui::EndGroup();
                if (gSelected >= 0 && ImGui::IsItemHovered()) ImGui::SetTooltip("Click to apply to the selected object");
                if (gSelected >= 0 && ImGui::IsItemClicked()) {
                    push_undo();
                    gProject.objects[gSelected].texture = t.name;
                    mark_dirty();
                }
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Meshes")) {
            if (ImGui::Button("Import OBJ...")) import_mesh();
            ImGui::SameLine();
            if (ImGui::Button("Built-in...")) ImGui::OpenPopup("builtin_mesh");
            if (ImGui::BeginPopup("builtin_mesh")) {
                for (auto &k : builtin_meshes()) if (ImGui::MenuItem(k.c_str())) add_builtin_asset(false, k);
                ImGui::EndPopup();
            }
            ImGui::BeginChild("meshlist");
            for (auto &m : gProject.meshes) {
                ImGui::PushID(m.name.c_str());
                if (ImGui::Selectable(m.name.c_str())) {
                    if (gSelected >= 0) {
                        push_undo();
                        gProject.objects[gSelected].mesh = m.name;
                        mark_dirty();
                    }
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip(gSelected >= 0 ? "Click to use for the selected object" : "%s", m.source.c_str());
                ImGui::SameLine(160);
                if (!m.error.empty()) ImGui::TextColored(rgb_color(1, 0.4f, 0.4f), "%s", m.error.c_str());
                else if (m.vertex_count() > kMaxMeshVertices)
                    ImGui::TextColored(rgb_color(1, 0.75f, 0.3f), "%d vertices: too many (max %d)", m.vertex_count(), kMaxMeshVertices);
                else ImGui::TextDisabled("%d vertices, %d triangles", m.vertex_count(), m.triangle_count());
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

static void draw_budget() {
    // What the generated game puts in the .narm image and asks of the device.
    std::vector<std::string> usedTex, usedMesh;
    int textureBytes = 0, meshBytes = 0, sceneTriangles = 0;
    unsigned vramBytes = 0;
    for (auto &o : gProject.objects) {
        MeshAsset *m = gProject.find_mesh(o.mesh);
        if (m) {
            sceneTriangles += m->triangle_count();
            if (std::find(usedMesh.begin(), usedMesh.end(), m->name) == usedMesh.end()) {
                usedMesh.push_back(m->name);
                meshBytes += (int)(m->positions.size() * 4 + m->uvs.size() * 4 + m->indices.size() * 2);
            }
        }
        TextureAsset *t = o.texture.empty() ? nullptr : gProject.find_texture(o.texture);
        if (t && std::find(usedTex.begin(), usedTex.end(), t->name) == usedTex.end()) {
            usedTex.push_back(t->name);
            textureBytes += (int)t->pixels.size() * 2;
            vramBytes += ev_image_vram_bytes(t->width, t->height);
        }
    }
    EvVram vram;
    ev_vram(&vram);
    // Collision: shapes the game gets.
    int colShapes = 0, colHullVerts = 0, colTriangles = 0, colTriggers = 0;
    std::vector<std::string> colNotes;
    for (auto &o : gProject.objects) {
        if (o.collider == ColliderNone) continue;
        std::vector<RuntimeShape> shapes;
        std::string note;
        collider_shapes(gProject, o, shapes, note);
        if (!note.empty()) colNotes.push_back("'" + o.name + "' collider: " + note);
        if (o.trigger) ++colTriggers;
        colShapes += (int)shapes.size();
        for (auto &r : shapes) {
            if (r.type == 4) colHullVerts += (int)r.verts.size() / 3;
            if (r.type == 5) colTriangles += (int)r.tris.size() / 3;
        }
    }
    if (ImGui::BeginTable("budget", 2, ImGuiTableFlags_SizingFixedFit)) {
        auto row = [](const char *label, const std::string &value) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextUnformatted(label);
            ImGui::TableNextColumn(); ImGui::TextUnformatted(value.c_str());
        };
        row("Objects", std::to_string(gProject.objects.size()) + " / " + std::to_string(kMaxObjects));
        row("Textures used", std::to_string(usedTex.size()) + " / " + std::to_string(kMaxImages) + "  (" +
                                 std::to_string(textureBytes / 1024) + " KB in the .narm)");
        row("Texture VRAM", std::to_string(vramBytes / 1024) + " KB of " + std::to_string(vram.capacity / 1024) +
                                " KB (padded to power-of-two sizes)");
        row("Mesh data", std::to_string(usedMesh.size()) + " meshes, " + std::to_string(meshBytes / 1024) + " KB");
        row("Scene triangles", std::to_string(sceneTriangles) + "  (" + std::to_string(gViewAccepted) + " drawn in this view)");
        row("Collision", std::to_string(colShapes) + " / 1024 shapes, " + std::to_string(colTriggers) + " triggers, " +
                             std::to_string(colHullVerts) + " hull vertices, " + std::to_string(colTriangles) +
                             " mesh triangles");
        ImGui::EndTable();
    }
    for (auto &n : colNotes) ImGui::TextColored(rgb_color(1, 0.75f, 0.3f), "%s", n.c_str());
    if (colShapes > 1024) ImGui::TextColored(rgb_color(1, 0.4f, 0.4f), "More than 1024 collision shapes: the game drops the rest");
    {
    }
    ImGui::Separator();
    int problems = 0;
    if (vram.capacity && vramBytes > vram.capacity) {
        ImGui::TextColored(rgb_color(1, 0.75f, 0.3f),
                           "The scene's textures need %u KB of VRAM; %u KB exist. The game evicts and re-uploads textures as "
                           "the view changes (the red HUD number shows upload KB). Keep each view's textures under the limit.",
                           vramBytes / 1024, vram.capacity / 1024);
        ++problems;
    }
    for (auto &o : gProject.objects) {
        MeshAsset *m = gProject.find_mesh(o.mesh);
        TextureAsset *t = o.texture.empty() ? nullptr : gProject.find_texture(o.texture);
        if (!m) { ImGui::TextColored(rgb_color(1, 0.4f, 0.4f), "'%s': missing mesh '%s'", o.name.c_str(), o.mesh.c_str()); ++problems; }
        else if (m->vertex_count() > kMaxMeshVertices) {
            ImGui::TextColored(rgb_color(1, 0.4f, 0.4f), "'%s': mesh has %d vertices (max %d), it will not be drawn", o.name.c_str(), m->vertex_count(), kMaxMeshVertices);
            ++problems;
        }
        if (!o.texture.empty() && !t) { ImGui::TextColored(rgb_color(1, 0.4f, 0.4f), "'%s': missing texture '%s'", o.name.c_str(), o.texture.c_str()); ++problems; }
        if (t && m && needs_repeat(o, m) && object_addressing(o, m, t) != 3u) {
            ImGui::TextColored(rgb_color(1, 0.75f, 0.3f), "'%s': '%s' is not power-of-two, so it cannot tile", o.name.c_str(), t->name.c_str());
            ++problems;
        }
    }
    if (!problems) ImGui::TextColored(rgb_color(0.5f, 0.9f, 0.5f), "No problems found. Frame time can only be measured on the MPC-2350.");
}

static void draw_log() {
    if (ImGui::SmallButton("Clear")) gLog.clear();
    ImGui::SameLine();
    if (ImGui::SmallButton("Open build folder") && gProjectOpen) {
        CreateDirectoryA(build_dir().c_str(), nullptr);
        ShellExecuteA(nullptr, "open", build_dir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    if (gJobs.busy()) {
        ImGui::SameLine();
        ImGui::TextColored(rgb_color(1, 0.85f, 0.4f), "%s...", gJobs.title().c_str());
    }
    ImGui::Separator();
    ImGui::BeginChild("logtext", ImVec2(0, 0), 0, ImGuiWindowFlags_HorizontalScrollbar);
    static unsigned seen = 0;
    auto lines = gLog.snapshot();
    for (auto &l : lines) {
        ImVec4 c = l.kind == LogError ? rgb_color(1, 0.45f, 0.45f) : l.kind == LogWarning ? rgb_color(1, 0.8f, 0.35f)
                 : l.kind == LogGood ? rgb_color(0.5f, 0.9f, 0.5f) : l.kind == LogTool ? rgb_color(0.7f, 0.7f, 0.7f)
                 : rgb_color(0.9f, 0.9f, 0.95f);
        ImGui::TextColored(c, "%s", l.text.c_str());
    }
    if (gLog.version() != seen) {
        seen = gLog.version();
        ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();
}

static bool gOpenNewProject;

static void draw_menu() {
    if (!ImGui::BeginMainMenuBar()) return;
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("New project...")) gOpenNewProject = true;
        if (ImGui::MenuItem("Open project...", "Ctrl+O")) {
            std::string f = open_file_dialog("MPC3D project (*.mpc3d)\0*.mpc3d\0", "Open project");
            if (!f.empty()) open_project(f);
        }
        if (ImGui::MenuItem("Save", "Ctrl+S", false, gProjectOpen)) save_project();
        ImGui::Separator();
        if (ImGui::MenuItem("Show project folder", nullptr, false, gProjectOpen))
            ShellExecuteA(nullptr, "open", gProject.dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (ImGui::MenuItem("Show data folder (game files, sounds)", nullptr, false, gProjectOpen)) {
            CreateDirectoryA(data_dir(gProject).c_str(), nullptr);
            ShellExecuteA(nullptr, "open", data_dir(gProject).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Exit")) PostMessageA(gWindow, WM_CLOSE, 0, 0);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        if (ImGui::MenuItem("Undo", "Ctrl+Z", false, !gUndo.empty())) restore(gUndo, gRedo);
        if (ImGui::MenuItem("Redo", "Ctrl+Y", false, !gRedo.empty())) restore(gRedo, gUndo);
        ImGui::Separator();
        if (ImGui::MenuItem("Copy", "Ctrl+C", false, gSelected >= 0)) copy_selected();
        if (ImGui::MenuItem("Paste", "Ctrl+V", false, !gClipboard.empty())) paste_clipboard();
        if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, gSelected >= 0)) duplicate_selected();
        if (ImGui::MenuItem("Delete", "Del", false, gSelected >= 0)) delete_selected();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Scene", gProjectOpen)) {
        for (int i = 0; i < (int)gProject.scenes.size(); ++i)
            if (ImGui::MenuItem(gProject.scenes[i].name.c_str(), nullptr, i == gProject.scene)) switch_scene(i);
        ImGui::Separator();
        if (ImGui::MenuItem("New scene...")) gOpenNewScene = true;
        if (ImGui::MenuItem("Rename scene...")) gOpenRenameScene = true;
        if (ImGui::MenuItem("Delete this scene", nullptr, false, gProject.scenes.size() > 1)) {
            int gone = gProject.scene;
            gProject.scenes.erase(gProject.scenes.begin() + gone);
            gProject.scene = -1;   // Nothing stored back: the edited copy is the one deleted
            int next = std::min(gone, (int)gProject.scenes.size() - 1);
            gProject.scene = next;
            gProject.settings = gProject.scenes[next].settings;
            gProject.objects = gProject.scenes[next].objects;
            select_only(-1);
            gUndo.clear();
            gRedo.clear();
            mark_dirty();
        }
        ImGui::TextDisabled("Scripts switch with game_load_scene(\"name\").");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Objects", gProjectOpen)) {
        if (ImGui::MenuItem("Add terrain...")) gOpenTerrain = true;
        ImGui::Separator();
        if (ImGui::MenuItem("Save selection as prefab...", nullptr, false, gSelected >= 0)) gOpenPrefabSave = true;
        if (ImGui::BeginMenu("Insert prefab")) {
            auto prefabs = project_prefabs(gProject);
            if (prefabs.empty()) ImGui::TextDisabled("No prefabs yet (prefabs\\*.prefab)");
            for (auto &n : prefabs) if (ImGui::MenuItem(n.c_str())) insert_prefab(n);
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem("Ground grid", nullptr, &gShowGrid);
        ImGui::MenuItem("All colliders", nullptr, &gShowColliders);
        ImGui::MenuItem("Sculpt terrain", "T", &gSculpt, !gProject.terrains.empty());
        if (ImGui::MenuItem("Focus selection", "F", false, gSelected >= 0)) focus_selected();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Build")) {
        if (ImGui::MenuItem("Play on PC", "F5", false, gProjectOpen && !gJobs.busy())) play();
        if (ImGui::MenuItem("Stop", "Shift+F5", false, program_running(gGame))) program_stop(gGame);
        if (ImGui::MenuItem("Deploy to MPC-2350 (.narm)", "F7", false, gProjectOpen && !gJobs.busy())) deploy();
        ImGui::EndMenu();
    }
    // Toolbar on the right of the menu bar.
    float x = ImGui::GetWindowWidth() - 330.0f;
    ImGui::SetCursorPosX(x);
    bool running = program_running(gGame);
    ImGui::BeginDisabled(!gProjectOpen || gJobs.busy());
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.5f, 0.25f, 1.0f));
    if (ImGui::Button(running ? " Restart (F5) " : " Play (F5) ")) play();
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!running);
    if (ImGui::Button(" Stop ")) program_stop(gGame);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!gProjectOpen || gJobs.busy());
    if (ImGui::Button(" Deploy .narm (F7) ")) deploy();
    ImGui::EndDisabled();
    ImGui::EndMainMenuBar();
}

static void draw_new_project_popup() {
    if (gOpenNewProject) { ImGui::OpenPopup("New project"); gOpenNewProject = false; snprintf(gNewName, sizeof gNewName, "my_game"); }
    if (ImGui::BeginPopupModal("New project", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Name:");
        ImGui::InputText("##projname", gNewName, sizeof gNewName);
        ImGui::TextDisabled("Created in %s\\projects\\%s", gRoot.c_str(), make_identifier(gNewName).c_str());
        if (ImGui::Button("Create")) {
            if (!gDirty || save_project()) create_project(gNewName);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

static void draw_project_popups() {
    static char name[64] = "";
    if (gOpenNewScene) { ImGui::OpenPopup("New scene"); gOpenNewScene = false; snprintf(name, sizeof name, "level%d", (int)gProject.scenes.size() + 1); }
    if (ImGui::BeginPopupModal("New scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Name:");
        ImGui::InputText("##scenename", name, sizeof name);
        ImGui::TextDisabled("It starts empty, with this scene's settings.");
        if (ImGui::Button("Create")) {
            if ((int)gProject.scenes.size() >= kMaxScenes) gLog.add(LogError, "A project holds at most 16 scenes");
            else {
                int i = project_add_scene(gProject, make_identifier(name));
                switch_scene(i);
                mark_dirty();
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (gOpenRenameScene) {
        ImGui::OpenPopup("Rename scene");
        gOpenRenameScene = false;
        snprintf(name, sizeof name, "%s", gProject.scenes[gProject.scene].name.c_str());
    }
    if (ImGui::BeginPopupModal("Rename scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("##scenerename", name, sizeof name);
        if (ImGui::Button("Rename")) {
            gProject.scenes[gProject.scene].name = make_identifier(name);
            mark_dirty();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (gOpenPrefabSave) { ImGui::OpenPopup("Save prefab"); gOpenPrefabSave = false; snprintf(name, sizeof name, "%s", gProject.objects[gSelected].name.c_str()); }
    if (ImGui::BeginPopupModal("Save prefab", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Prefab name (prefabs\\<name>.prefab):");
        ImGui::InputText("##prefabname", name, sizeof name);
        ImGui::TextDisabled("%d object(s); insert copies with Objects > Insert prefab, in any scene.", (int)selection().size());
        if (ImGui::Button("Save")) {
            std::string error;
            if (prefab_save(gProject, make_identifier(name), selected_objects(), error))
                gLog.add(LogGood, "Saved prefab '" + make_identifier(name) + "'");
            else
                gLog.add(LogError, error);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    static float tSize = 64.0f, tHeight = 6.0f;
    static int tCells = 64, tSeed = 1;
    static std::string tTexture;
    if (gOpenTerrain) {
        ImGui::OpenPopup("Add terrain");
        gOpenTerrain = false;
        snprintf(name, sizeof name, "terrain");
        if (tTexture.empty() && gProject.find_texture("checker")) tTexture = "checker";
    }
    if (ImGui::BeginPopupModal("Add terrain", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Name", name, sizeof name);
        ImGui::DragFloat("Size (units)", &tSize, 1.0f, 4.0f, 2000.0f);
        ImGui::SliderInt("Cells per side", &tCells, 8, 256);
        ImGui::DragFloat("Hill height", &tHeight, 0.1f, 0.0f, 200.0f);
        ImGui::InputInt("Seed", &tSeed);
        std::vector<std::string> texNames;
        for (auto &t : gProject.textures) texNames.push_back(t.name);
        if (ImGui::BeginCombo("Texture", tTexture.empty() ? "(none)" : tTexture.c_str())) {
            if (ImGui::Selectable("(none)", tTexture.empty())) tTexture.clear();
            for (auto &n : texNames) if (ImGui::Selectable(n.c_str(), n == tTexture)) tTexture = n;
            ImGui::EndCombo();
        }
        int chunks = (tCells + kTerrainChunk - 1) / kTerrainChunk;
        ImGui::TextDisabled("%d x %d chunk objects (each %d x %d cells, culled on their own).", chunks, chunks, kTerrainChunk, kTerrainChunk);
        if (ImGui::Button("Create")) {
            create_terrain(name, tSize, tCells, tHeight, tSeed, tTexture);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

static void handle_shortcuts() {
    ImGuiIO &io = ImGui::GetIO();
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)) save_project();
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_O)) {
        std::string f = open_file_dialog("MPC3D project (*.mpc3d)\0*.mpc3d\0", "Open project");
        if (!f.empty()) open_project(f);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
        if (io.KeyShift) program_stop(gGame);
        else play();
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F7, false)) deploy();
    if (io.WantTextInput) return;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z)) restore(gUndo, gRedo);
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Y)) restore(gRedo, gUndo);
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_D)) duplicate_selected();
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_C)) copy_selected();
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_V)) paste_clipboard();
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Right) && ImGui::IsKeyPressed(ImGuiKey_T, false) && !gProject.terrains.empty())
        gSculpt = !gSculpt;
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) delete_selected();
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Right) && ImGui::IsKeyPressed(ImGuiKey_F, false)) focus_selected();
}

static void draw_ui() {
    if (void *launched = gLaunched.exchange(nullptr)) {
        program_stop(gGame);
        gGame = launched;
    }
    handle_shortcuts();
    draw_menu();
    draw_new_project_popup();
    if (gProjectOpen) draw_project_popups();

    const ImGuiViewport *vp = ImGui::GetMainViewport();
    float top = vp->WorkPos.y, left = vp->WorkPos.x;
    float W = vp->WorkSize.x, H = vp->WorkSize.y;
    float leftW = std::max(240.0f, W * 0.17f), rightW = std::max(300.0f, W * 0.21f);
    float bottomH = std::max(170.0f, H * 0.24f);
    float centerW = W - leftW - rightW;
    ImGuiWindowFlags fixed = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoBringToFrontOnFocus;
    auto place = [&](float x, float y, float w, float h) {
        ImGui::SetNextWindowPos(ImVec2(left + x, top + y));
        ImGui::SetNextWindowSize(ImVec2(w, h));
    };

    if (!gProjectOpen) {
        place(0, 0, W, H);
        ImGui::Begin("Welcome", nullptr, fixed | ImGuiWindowFlags_NoTitleBar);
        ImGui::Text("MPC3D Editor");
        ImGui::TextDisabled("Make 3D games for the MPC-2350. Play them natively on this PC, then deploy a .narm.");
        if (ImGui::Button("New project...")) gOpenNewProject = true;
        ImGui::SameLine();
        if (ImGui::Button("Open project...")) {
            std::string f = open_file_dialog("MPC3D project (*.mpc3d)\0*.mpc3d\0", "Open project");
            if (!f.empty()) open_project(f);
        }
        ImGui::Separator();
        draw_log();
        ImGui::End();
        return;
    }

    place(0, 0, leftW, (H - bottomH) * 0.55f);
    ImGui::Begin("Scene objects", nullptr, fixed);
    draw_outliner();
    ImGui::End();

    place(0, (H - bottomH) * 0.55f, leftW, (H - bottomH) * 0.45f);
    ImGui::Begin("Assets", nullptr, fixed);
    draw_assets();
    ImGui::End();

    place(leftW, 0, centerW, H - bottomH);
    ImGui::Begin("Scene view", nullptr, fixed | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    draw_scene_view();
    ImGui::End();

    place(leftW + centerW, 0, rightW, H - bottomH);
    ImGui::Begin(gSelected >= 0 ? "Inspector###inspector" : "Scene settings###inspector", nullptr, fixed);
    draw_inspector();
    ImGui::End();

    place(0, H - bottomH, W, bottomH);
    ImGui::Begin("Output", nullptr, fixed | ImGuiWindowFlags_NoTitleBar);
    if (ImGui::BeginTabBar("bottom")) {
        if (ImGui::BeginTabItem("Build log", nullptr, gBottomTab == 1 ? ImGuiTabItemFlags_SetSelected : 0)) {
            draw_log();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Device budget", nullptr, gBottomTab == 2 ? ImGuiTabItemFlags_SetSelected : 0)) {
            draw_budget();
            ImGui::EndTabItem();
        }
        gBottomTab = 0;
        ImGui::EndTabBar();
    }
    ImGui::End();

    if (!gStatus.empty()) {
        gLog.add(LogInfo, gStatus);
        gStatus.clear();
    }
}

// ---- Window and main loop -------------------------------------------------------

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
    switch (msg) {
    case WM_CLOSE:
        if (gDirty) {
            int answer = MessageBoxA(hwnd, "Save changes to the project?", "MPC3D Editor", MB_YESNOCANCEL | MB_ICONQUESTION);
            if (answer == IDCANCEL) return 0;
            if (answer == IDYES && !save_project()) return 0;
        }
        gQuitRequested = true;
        return 0;
    case WM_SYSCOMMAND:
        if ((wp & 0xfff0) == SC_KEYMENU) return 0;   // No ALT application menu
        break;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

typedef HGLRC (WINAPI *PFN_wglCreateContextAttribsARB)(HDC, HGLRC, const int *);
typedef BOOL (WINAPI *PFN_wglSwapIntervalEXT)(int);

static bool create_gl(HWND hwnd) {
    gDc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    int format = ChoosePixelFormat(gDc, &pfd);
    if (!format || !SetPixelFormat(gDc, format, &pfd)) return false;
    HGLRC legacy = wglCreateContext(gDc);
    if (!legacy || !wglMakeCurrent(gDc, legacy)) return false;
    auto createAttribs = (PFN_wglCreateContextAttribsARB)wglGetProcAddress("wglCreateContextAttribsARB");
    if (createAttribs) {
        const int attributes[] = { 0x2091, 3, 0x2092, 3, 0x9126, 0x0001, 0 };   // 3.3 core
        HGLRC core = createAttribs(gDc, nullptr, attributes);
        if (core) {
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(legacy);
            wglMakeCurrent(gDc, core);
        }
    }
    auto swapInterval = (PFN_wglSwapIntervalEXT)wglGetProcAddress("wglSwapIntervalEXT");
    if (swapInterval) swapInterval(1);
    return true;
}

static void save_window_bmp(const std::string &path, int w, int h) {
    std::vector<unsigned char> rgba((size_t)w * h * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) return;
    int row = (w * 3 + 3) & ~3;
    unsigned imageBytes = (unsigned)(row * h), fileBytes = 54 + imageBytes;
    unsigned char header[54] = { 'B', 'M' };
    memcpy(header + 2, &fileBytes, 4);
    unsigned v = 54; memcpy(header + 10, &v, 4);
    v = 40; memcpy(header + 14, &v, 4);
    memcpy(header + 18, &w, 4);
    memcpy(header + 22, &h, 4);
    header[26] = 1; header[28] = 24;
    memcpy(header + 34, &imageBytes, 4);
    fwrite(header, 1, 54, f);
    std::vector<unsigned char> line(row, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const unsigned char *p = &rgba[((size_t)y * w + x) * 4];
            line[x * 3] = p[2]; line[x * 3 + 1] = p[1]; line[x * 3 + 2] = p[0];
        }
        fwrite(line.data(), 1, row, f);
    }
    fclose(f);
}

// --edit-test DIR: the editing commands behind the UI on a new project in DIR:
// scenes, terrain and sculpting, copy/paste, prefabs, group commands, saving
// and reloading. Prints each check; the exit code is the failure count.
static int edit_test(const std::string &dir) {
    int failures = 0;
    auto check = [&](const char *what, bool ok) {
        printf("%-58s %s\n", what, ok ? "PASS" : "FAIL");
        if (!ok) ++failures;
    };
    CreateDirectoryA(dir.c_str(), nullptr);
    std::string path = dir + "\\edit_test.mpc3d", error;
    DeleteFileA(path.c_str());
    Project fresh;
    check("create a project", project_create(fresh, path, error));
    gProject = std::move(fresh);
    gProjectOpen = true;
    select_only(-1);
    size_t mainObjects = gProject.objects.size();

    // A second scene, then a terrain in it.
    int second = project_add_scene(gProject, "level2");
    switch_scene(second);
    check("a new scene starts empty and is edited", gProject.scene == 1 && gProject.objects.empty() && gProject.scenes.size() == 2);
    create_terrain("hills", 64.0f, 64, 4.0f, 3, "checker");
    TerrainAsset *ter = gProject.find_terrain("hills");
    check("the terrain has 2x2 chunk objects with mesh colliders",
          ter && gProject.objects.size() == 4 && gProject.objects[0].collider == ColliderMesh && gProject.objects[0].smooth);
    MeshAsset *chunk = ter ? gProject.find_mesh(terrain_chunk_mesh_name(*ter, 0, 0)) : nullptr;
    check("a chunk mesh is 33x33 vertices with normals", chunk && chunk->vertex_count() == 33 * 33 &&
          chunk->normals.size() == chunk->positions.size());

    // Sculpting at the terrain's center (a corner of all four chunks).
    float before = ter ? ter->heights[(size_t)32 * 65 + 32] : 0.0f;
    float meshBefore = chunk ? chunk->positions[(32 * 33 + 32) * 3 + 1] : 0.0f;
    float hit[3] = { 0.0f, before, 0.0f };
    gBrushMode = 0; gBrushRadius = 4.0f; gBrushStrength = 3.0f;
    for (int i = 0; i < 60; ++i) sculpt_brush(gProject.objects[0], *ter, hit, 1.0f / 60.0f);
    float raised = ter->heights[(size_t)32 * 65 + 32];
    chunk = gProject.find_mesh(terrain_chunk_mesh_name(*ter, 0, 0));
    check("raising lifts the center by strength x time", std::fabs(raised - before - 3.0f) < 0.01f);
    check("the touched chunk mesh follows the heights", std::fabs(chunk->positions[(32 * 33 + 32) * 3 + 1] - meshBefore - 3.0f) < 0.01f);
    MeshAsset *other = gProject.find_mesh(terrain_chunk_mesh_name(*ter, 1, 1));
    check("the neighbouring chunk shares the edge vertex", other && std::fabs(other->positions[1] - raised) < 1e-5f);
    float farHeight = ter->heights[0];
    gBrushMode = 2;
    for (int i = 0; i < 120; ++i) sculpt_brush(gProject.objects[0], *ter, hit, 1.0f / 60.0f);
    check("smoothing lowers the raised peak, far heights unchanged",
          ter->heights[(size_t)32 * 65 + 32] < raised - 0.1f && ter->heights[0] == farHeight);
    gBrushMode = 3; gFlattenHeight = 1.25f;
    for (int i = 0; i < 300; ++i) sculpt_brush(gProject.objects[0], *ter, hit, 1.0f / 60.0f);
    check("flattening pulls the center to the flatten height", std::fabs(ter->heights[(size_t)32 * 65 + 32] - 1.25f) < 0.05f);
    gBrushMode = 1;
    float flat = ter->heights[(size_t)32 * 65 + 32];
    sculpt_brush(gProject.objects[0], *ter, hit, 0.5f);
    check("lowering", std::fabs(ter->heights[(size_t)32 * 65 + 32] - (flat - 1.5f)) < 0.01f);

    // Copy two chunks, paste them into the main scene.
    select_only(0);
    toggle_select(1);
    check("Ctrl+click selects a group", selection().size() == 2);
    copy_selected();
    switch_scene(0);
    paste_clipboard();
    check("paste into another scene adds the copies, selected",
          gProject.objects.size() == mainObjects + 2 && selection().size() == 2 &&
          gProject.objects[mainObjects].mesh == terrain_chunk_mesh_name(*ter, 0, 0));
    // Duplicate and delete act on the group.
    duplicate_selected();
    check("duplicate copies the whole group", gProject.objects.size() == mainObjects + 4 && selection().size() == 2);
    delete_selected();
    check("delete removes the whole group", gProject.objects.size() == mainObjects + 2);
    // A prefab of the two pasted chunks, inserted again.
    select_only((int)mainObjects);
    toggle_select((int)mainObjects + 1);
    check("save the selection as a prefab", prefab_save(gProject, "two_chunks", selected_objects(), error));
    check("the prefab is listed", project_prefabs(gProject) == std::vector<std::string>{ "two_chunks" });
    insert_prefab("two_chunks");
    check("insert the prefab (unique names)", gProject.objects.size() == mainObjects + 4 &&
          gProject.objects[mainObjects + 2].name != gProject.objects[mainObjects].name);

    // New object options, then save and reload.
    gProject.objects[0].billboard = 1;
    gProject.objects[1].is_template = true;
    gProject.objects[1].behaviour = BehaviourParticles;
    gProject.settings.fog = true;
    gProject.settings.fog_start = 5; gProject.settings.fog_end = 50;
    gProject.settings.sky_gradient = true;
    gProject.settings.controller = ControllerThird;
    gProject.settings.avatar = gProject.objects[0].name;
    size_t mainCount = gProject.objects.size();
    std::vector<float> heights = ter->heights;
    check("save", project_save(gProject, error));
    Project loaded;
    check("reload", project_load(loaded, path, error));
    check("two scenes come back, the first edited", loaded.scenes.size() == 2 && loaded.scene == 0 &&
          loaded.scenes[1].name == "level2" && loaded.objects.size() == mainCount && loaded.scenes[1].objects.size() == 4);
    check("object options and scene settings come back",
          loaded.objects[0].billboard == 1 && loaded.objects[1].is_template && loaded.objects[1].behaviour == BehaviourParticles &&
          loaded.settings.fog && loaded.settings.fog_end == 50 && loaded.settings.sky_gradient &&
          loaded.settings.controller == ControllerThird && loaded.settings.avatar == gProject.objects[0].name &&
          loaded.scenes[1].objects[0].smooth);
    TerrainAsset *lt = loaded.find_terrain("hills");
    check("the sculpted heights come back from terrains\\hills.hmap", lt && lt->heights == heights);
    MeshAsset *lc = loaded.find_mesh(terrain_chunk_mesh_name(*lt, 0, 0));
    check("chunk meshes are rebuilt on load", lc && lc->vertex_count() == 33 * 33);
    gProject = std::move(loaded);
    std::vector<std::string> warnings;
    check("code generation for both scenes", codegen_write(gProject, dir + "\\edit_test.tc", error, warnings));
    printf("%d failure(s)\n", failures);
    return failures;
}

// --decompose-test: convex decomposition of the built-in concave meshes.
// Checks that every piece is convex, that the pieces' volume stays close to
// the mesh's, and that empty space (the arch's tunnel, the air above the
// lower steps) stays empty while solid parts are covered.
static int decompose_test() {
    int failures = 0;
    auto inside_any = [](const DecomposeResult &d, float x, float y, float z) {
        for (auto &h : d.pieces) {
            bool in = true;
            for (size_t i = 0; i + 3 < h.planes.size() + 1 && i < h.planes.size(); i += 4)
                if (h.planes[i] * x + h.planes[i + 1] * y + h.planes[i + 2] * z > h.planes[i + 3] + 1e-4f) { in = false; break; }
            if (in) return true;
        }
        return false;
    };
    struct Case { const char *mesh; float empty[2][3]; float solid[2][3]; };
    const Case cases[] = {
        { "arch", { { 0.0f, -0.2f, 0.0f }, { 0.0f, -0.4f, 0.1f } }, { { -0.375f, 0.0f, 0.0f }, { 0.0f, 0.35f, 0.0f } } },
        { "stairs", { { 0.0f, -0.1f, -0.4f }, { 0.0f, 0.2f, -0.1f } }, { { 0.0f, 0.4f, 0.4f }, { 0.0f, -0.4f, -0.4f } } },
    };
    for (auto &c : cases) {
        MeshAsset m;
        m.name = c.mesh;
        m.source = std::string("builtin:") + c.mesh;
        mesh_load(m, ".");
        DecomposeParams params;   // Editor defaults
        const DecomposeResult &d = decompose(m, params);
        bool convex = true;
        for (auto &h : d.pieces)
            for (size_t v = 0; v < h.verts.size(); v += 3)
                for (size_t i = 0; i < h.planes.size(); i += 4)
                    if (h.planes[i] * h.verts[v] + h.planes[i + 1] * h.verts[v + 1] + h.planes[i + 2] * h.verts[v + 2] >
                        h.planes[i + 3] + 1e-4f) convex = false;
        float ratio = d.mesh_volume > 0 ? d.hull_volume / d.mesh_volume : 0;
        bool empty = !inside_any(d, c.empty[0][0], c.empty[0][1], c.empty[0][2]) &&
                     !inside_any(d, c.empty[1][0], c.empty[1][1], c.empty[1][2]);
        bool solid = inside_any(d, c.solid[0][0], c.solid[0][1], c.solid[0][2]) &&
                     inside_any(d, c.solid[1][0], c.solid[1][1], c.solid[1][2]);
        bool ok = d.pieces.size() >= 2 && convex && ratio > 0.85f && ratio < 1.35f && empty && solid;
        printf("%-7s %s: %zu pieces (%d voxels), hull/mesh volume %.2f, convex %s, empty space kept %s, solid covered %s, %.0f ms\n",
               c.mesh, ok ? "PASS" : "FAIL", d.pieces.size(), d.voxels, ratio, convex ? "yes" : "NO", empty ? "yes" : "NO",
               solid ? "yes" : "NO", d.milliseconds);
        if (!ok) ++failures;
    }
    return failures;
}

// Headless --build: generate and build, print the log, return an exit code.
static int headless_build(const std::string &what) {
    if (!gProjectOpen) { fprintf(stderr, "no project\n"); return 2; }
    bool ok = generate();
    if (ok && (what == "pc" || what == "both")) {
        ok = build_pc_now();
        int copied = 0;
        std::string error;
        if (ok && !copy_tree(data_dir(gProject), pc_data(), true, copied, error)) gLog.add(LogWarning, "Data folder: " + error);
    }
    if (ok && (what == "narm" || what == "both")) ok = build_narm_now();
    for (auto &l : gLog.snapshot()) printf("%s\n", l.text.c_str());
    return ok ? 0 : 1;
}

int main(int argc, char **argv) {
    std::string projectArg, screenshot, buildWhat, selectName, createName;
    bool pickTest = false, cameraOverride = false;
    float cameraValues[5] = { 0, 0, 0, 0, 0 };
    int frames = 10, width = 1600, height = 960;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        std::string next = i + 1 < argc ? argv[i + 1] : "";
        if (a == "--screenshot") { screenshot = next; ++i; }
        else if (a == "--frames") { frames = atoi(next.c_str()); ++i; }
        else if (a == "--build") { buildWhat = next; ++i; }
        else if (a == "--select") { selectName = next; ++i; }
        else if (a == "--size") { sscanf(next.c_str(), "%dx%d", &width, &height); ++i; }
        else if (a == "--create") { createName = next; ++i; }
        else if (a == "--pick-test") pickTest = true;
        else if (a == "--camera") {
            // x,y,z,yaw,pitch (degrees): the scene view's camera after opening.
            float c[5];
            if (sscanf(next.c_str(), "%f,%f,%f,%f,%f", &c[0], &c[1], &c[2], &c[3], &c[4]) == 5) {
                cameraOverride = true;
                for (int k = 0; k < 5; ++k) cameraValues[k] = c[k];
            }
            ++i;
        }
        else if (a == "--decompose-test") return decompose_test();
        else if (a == "--edit-test") return edit_test(next);
        else projectArg = a;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    gRoot = find_engine_root();
    ImGui_ImplWin32_EnableDpiAwareness();
    float dpi = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY));
    if (!screenshot.empty()) dpi = 1.0f;

    WNDCLASSEXA wc = { sizeof wc };
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = window_proc;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = "MPC3DEditor";
    RegisterClassExA(&wc);
    RECT r = { 0, 0, (LONG)(width * dpi), (LONG)(height * dpi) };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    gWindow = CreateWindowA("MPC3DEditor", "MPC3D Editor", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                            r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
    if (!gWindow || !create_gl(gWindow)) {
        MessageBoxA(nullptr, "OpenGL 3.3 is required.", "MPC3D Editor", MB_ICONERROR);
        return 1;
    }
    if (!ev_init()) {
        MessageBoxA(nullptr, "Cannot initialize the scene renderer (OpenGL 3.3).", "MPC3D Editor", MB_ICONERROR);
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    static std::string iniPath = exe_dir() + "\\mpc3d_editor.ini";
    io.IniFilename = iniPath.c_str();
    ImGui::StyleColorsDark();
    ImGuiStyle &style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.FrameRounding = 3.0f;
    style.GrabRounding = 3.0f;
    style.WindowBorderSize = 1.0f;
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.11f, 0.12f, 0.14f, 1.0f);
    style.Colors[ImGuiCol_Header] = ImVec4(0.24f, 0.36f, 0.55f, 0.8f);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.3f, 0.45f, 0.68f, 0.8f);
    style.ScaleAllSizes(dpi);
    style.FontScaleDpi = dpi;
    const char *uiFont = "C:\\Windows\\Fonts\\segoeui.ttf";
    if (file_exists(uiFont)) io.Fonts->AddFontFromFileTTF(uiFont, 16.0f);
    ImGui_ImplWin32_InitForOpenGL(gWindow);
    ImGui_ImplOpenGL3_Init("#version 330");

    if (!createName.empty()) {
        bool ok = create_project(createName);
        for (auto &l : gLog.snapshot()) printf("%s\n", l.text.c_str());
        return ok ? 0 : 1;
    }
    if (projectArg.empty()) {
        std::string demo = gRoot + "\\projects\\demo\\demo.mpc3d";
        if (file_exists(demo)) projectArg = demo;
    }
    if (!projectArg.empty()) open_project(projectArg);
    if (!selectName.empty()) select_only(gProject.find_object(selectName));
    if (cameraOverride) {
        for (int k = 0; k < 3; ++k) gCam.pos[k] = cameraValues[k];
        gCam.yaw = cameraValues[3] * kDeg;
        gCam.pitch = cameraValues[4] * kDeg;
    }
    if (!buildWhat.empty()) return headless_build(buildWhat);

    if (screenshot.empty()) {
        ShowWindow(gWindow, SW_SHOWDEFAULT);
        UpdateWindow(gWindow);
    } else {
        ShowWindow(gWindow, SW_SHOWNOACTIVATE);
    }
    gLog.add(LogInfo, "Engine: " + gRoot);

    int frame = 0;
    while (!gQuitRequested) {
        MSG msg;
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (IsIconic(gWindow)) { Sleep(20); continue; }
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        draw_ui();
        ImGui::Render();
        RECT client;
        GetClientRect(gWindow, &client);
        glViewport(0, 0, client.right, client.bottom);
        glClearColor(0.08f, 0.08f, 0.09f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (!screenshot.empty() && ++frame >= frames) {
            save_window_bmp(screenshot, client.right, client.bottom);
            printf("Saved %s (%u of %u triangles drawn, device GPU estimate %.1f ms)\n", screenshot.c_str(),
                   gViewAccepted, gViewTriangles, gViewGpuMs);
            if (pickTest) {
                // The camera of the last scene-view frame is still current.
                for (auto &o : gProject.objects) {
                    float s[2];
                    if (!o.visible || !ev_project(o.pos, s) || s[0] < 0 || s[0] >= 640 || s[1] < 0 || s[1] >= 480) {
                        printf("pick %-12s off screen\n", o.name.c_str());
                        continue;
                    }
                    int hit = pick_object(s[0], s[1]);
                    printf("pick %-12s at (%3.0f,%3.0f) -> %s\n", o.name.c_str(), s[0], s[1],
                           hit >= 0 ? gProject.objects[hit].name.c_str() : "(nothing)");
                }
            }
            break;
        }
        SwapBuffers(gDc);
    }
    gJobs.wait();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    return 0;
}
