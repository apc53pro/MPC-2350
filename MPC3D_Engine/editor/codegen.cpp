// codegen.cpp - writes an MPC3D project as one Tiny-C source file.
//
// The file includes engine/game.tch, holds the used textures and meshes as
// constant arrays, includes the used scripts, defines a setup function per
// scene and game_setup() (textures, and the scene table). The
// same file compiles with NARMCC (the MPC-2350 build) and MSVC (the PC
// player). It sticks to Tiny-C: flat constant initializers, f-suffixed float
// literals, pointers set at run time.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

#include "collision_build.h"
#include "editor.h"

const char *const kColliderNames[ColliderTypeCount] = { "None", "Box", "Sphere", "Capsule", "Convex hull",
                                                         "Triangle mesh", "Convex decomposition" };

// ---- Colliders as the game gets them -------------------------------------------------

static RuntimeShape hull_shape(const std::vector<float> &meshVerts, const float *scale, std::string &note) {
    RuntimeShape r;
    r.type = 4;
    std::vector<float> scaled(meshVerts.size());
    for (size_t i = 0; i < meshVerts.size(); ++i) scaled[i] = meshVerts[i] * scale[i % 3];
    Hull h;
    if (!build_hull(scaled, (int)scaled.size() / 3 + 1, h)) { note = "could not build a convex hull"; r.type = 0; return r; }
    r.verts = h.verts;
    r.planes = h.planes;
    r.edges = h.edges;
    return r;
}

void collider_shapes(Project &p, const SceneObject &o, std::vector<RuntimeShape> &shapes, std::string &note) {
    shapes.clear();
    note.clear();
    if (o.collider == ColliderNone) return;
    MeshAsset *m = p.find_mesh(o.mesh);
    float s[3] = { std::fabs(o.scale[0]), std::fabs(o.scale[1]), std::fabs(o.scale[2]) };
    float c[3], size[3];
    for (int k = 0; k < 3; ++k) {
        if (o.collider_auto && m && !m->positions.empty()) {
            c[k] = 0.5f * (m->bmin[k] + m->bmax[k]);
            size[k] = m->bmax[k] - m->bmin[k];
        } else {
            c[k] = o.col_center[k];
            size[k] = o.col_size[k];
        }
    }
    RuntimeShape r;
    for (int k = 0; k < 3; ++k) r.c[k] = c[k] * s[k];
    switch (o.collider) {
    case ColliderBox:
        r.type = 2;
        for (int k = 0; k < 3; ++k) r.h[k] = std::max(0.5f * size[k] * s[k], 0.005f);
        shapes.push_back(r);
        break;
    case ColliderSphere: {
        r.type = 1;
        float radius = o.collider_auto ? 0.5f * std::max({ size[0], size[1], size[2] }) : o.col_size[0];
        r.h[0] = std::max(radius * std::max({ s[0], s[1], s[2] }), 0.005f);
        shapes.push_back(r);
        break;
    }
    case ColliderCapsule: {
        r.type = 3;
        float radius = o.collider_auto ? 0.5f * std::max(size[0], size[2]) : o.col_size[0];
        float height = o.collider_auto ? size[1] : o.col_size[1];
        r.h[0] = std::max(radius * std::max(s[0], s[2]), 0.005f);
        r.h[1] = std::max(0.0f, 0.5f * height * s[1] - r.h[0]);
        shapes.push_back(r);
        break;
    }
    case ColliderHull: {
        if (!m) { note = "missing mesh"; return; }
        const Hull &h = mesh_hull(*m, std::clamp(o.hull_verts, 4, 64));
        if (h.verts.empty()) { note = "could not build a convex hull of the mesh"; return; }
        RuntimeShape hs = hull_shape(h.verts, s, note);
        if (hs.type) shapes.push_back(hs);
        break;
    }
    case ColliderDecomposed: {
        if (!m) { note = "missing mesh"; return; }
        DecomposeParams params;
        params.resolution = std::clamp(o.decomp_resolution, 8, 96);
        params.max_pieces = std::clamp(o.decomp_pieces, 1, 64);
        params.max_verts = std::clamp(o.hull_verts, 4, 64);
        params.concavity = std::clamp(o.decomp_concavity, 0.0005f, 0.5f);
        const DecomposeResult &d = decompose(*m, params);
        if (!d.note.empty()) note = d.note;
        for (auto &piece : d.pieces) {
            RuntimeShape hs = hull_shape(piece.verts, s, note);
            if (hs.type) shapes.push_back(hs);
        }
        if (shapes.empty() && note.empty()) note = "decomposition produced no pieces";
        break;
    }
    case ColliderMesh: {
        MeshAsset *cm = o.col_mesh.empty() ? m : p.find_mesh(o.col_mesh);
        if (!cm) { note = "missing collision mesh '" + o.col_mesh + "'"; return; }
        if (cm->triangle_count() > 16384) { note = "more than 16384 triangles: use a simpler collision mesh"; return; }
        r.type = 5;
        r.verts.resize(cm->positions.size());
        for (size_t i = 0; i < cm->positions.size(); ++i) r.verts[i] = cm->positions[i] * s[i % 3];
        r.tris = cm->indices;
        shapes.push_back(r);
        break;
    }
    }
}

bool is_pow2(int n) { return n > 0 && (n & (n - 1)) == 0; }

static bool uv_outside_unit(const MeshAsset *m, int axis) {
    if (!m) return false;
    for (size_t i = axis; i < m->uvs.size(); i += 2)
        if (m->uvs[i] < -0.0001f || m->uvs[i] > 1.0001f) return true;
    return false;
}

bool needs_repeat(const SceneObject &o, const MeshAsset *m) {
    return std::fabs(o.tiling[0] - 1.0f) > 1e-6f || std::fabs(o.tiling[1] - 1.0f) > 1e-6f ||
           uv_outside_unit(m, 0) || uv_outside_unit(m, 1);
}

// PF_U_REPEAT (1) / PF_V_REPEAT (2) where the object's UVs leave 0..1 and the
// texture size allows it (the GPU repeats power-of-two sizes only).
unsigned object_addressing(const SceneObject &o, const MeshAsset *m, const TextureAsset *t) {
    if (!t) return 0;
    unsigned a = 0;
    if ((std::fabs(o.tiling[0] - 1.0f) > 1e-6f || uv_outside_unit(m, 0)) && is_pow2(t->width)) a |= 1;
    if ((std::fabs(o.tiling[1] - 1.0f) > 1e-6f || uv_outside_unit(m, 1)) && is_pow2(t->height)) a |= 2;
    return a;
}

unsigned object_rgb(const SceneObject &o) {
    auto c = [](float v) { return (unsigned)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
    return c(o.color[0]) | (c(o.color[1]) << 8) | (c(o.color[2]) << 16);
}

// A Tiny-C float literal: fixed notation with an f suffix.
static std::string flit(float v) {
    if (!std::isfinite(v)) v = 0.0f;
    char buf[64];
    snprintf(buf, sizeof buf, "%.6f", v);
    std::string s = buf;
    while (s.size() > 1 && s.back() == '0' && s[s.size() - 2] != '.') s.pop_back();
    if (s == "-0.0") s = "0.0";
    return s + "f";
}

static std::string c_string(const std::string &s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

static const float kDegrees = 3.14159265f / 180.0f;

// Objects whose mesh the game never draws: the editor shows it as a marker.
static bool draws_mesh(const SceneObject &o) {
    return !o.billboard && o.behaviour != BehaviourParticles && o.behaviour != BehaviourCameraKey;
}

static void write_floats(FILE *f, const std::vector<float> &v, int per_line) {
    for (size_t i = 0; i < v.size(); ++i)
        fprintf(f, "%s%s%s", i % per_line ? " " : "\n    ", flit(v[i]).c_str(), i + 1 < v.size() ? "," : "");
}

static unsigned color_rgb(const float *c) {
    SceneObject o;
    o.color[0] = c[0]; o.color[1] = c[1]; o.color[2] = c[2];
    return object_rgb(o);
}

bool codegen_write(const Project &p, const std::string &out_path, std::string &error,
                   std::vector<std::string> &warnings) {
    Project &proj = const_cast<Project &>(p);
    int sceneCount = std::max(1, (int)p.scenes.size());
    if (sceneCount > kMaxScenes) {
        error = "the project has " + std::to_string(sceneCount) + " scenes; the runtime holds " + std::to_string(kMaxScenes);
        return false;
    }
    // What the scenes use.
    std::vector<const TextureAsset *> textures;
    std::vector<const MeshAsset *> meshes;
    std::set<std::string> smoothMeshes;
    std::vector<std::string> scripts;
    std::set<std::string> seen;
    bool anyFog = false;
    for (int si = 0; si < sceneCount; ++si) {
        const auto &objects = scene_objects(p, si);
        const SceneSettings &st = scene_settings(p, si);
        std::string where = sceneCount > 1 ? " (scene '" + p.scenes[si].name + "')" : "";
        if (st.fog) anyFog = true;
        if ((int)objects.size() > kMaxObjects) {
            error = "a scene has " + std::to_string(objects.size()) + " objects" + where + "; the runtime holds " +
                    std::to_string(kMaxObjects);
            return false;
        }
        int emitters = 0, keys = 0;
        for (auto &o : objects) {
            if (o.behaviour == BehaviourParticles && !o.is_template) ++emitters;
            if (o.behaviour == BehaviourCameraKey) ++keys;
            if (draws_mesh(o)) {
                MeshAsset *m = proj.find_mesh(o.mesh);
                if (!m) { error = "object '" + o.name + "'" + where + " uses missing mesh '" + o.mesh + "'"; return false; }
                if (!m->error.empty() || m->indices.empty()) { error = "mesh '" + m->name + "': " + m->error; return false; }
                if (seen.insert("m:" + m->name).second) meshes.push_back(m);
                if (o.smooth && o.lit) smoothMeshes.insert(m->name);
                if (m->vertex_count() > kMaxMeshVertices)
                    warnings.push_back("mesh '" + m->name + "' has " + std::to_string(m->vertex_count()) +
                                       " vertices; the engine draws at most " + std::to_string(kMaxMeshVertices) +
                                       " per mesh, so '" + o.name + "' will not appear");
            }
            if (!o.texture.empty()) {
                TextureAsset *t = proj.find_texture(o.texture);
                if (!t) { error = "object '" + o.name + "'" + where + " uses missing texture '" + o.texture + "'"; return false; }
                if (!t->error.empty() || t->pixels.empty()) { error = "texture '" + t->name + "': " + t->error; return false; }
                if (seen.insert("t:" + t->name).second) textures.push_back(t);
                MeshAsset *m = proj.find_mesh(o.mesh);
                if (draws_mesh(o) && needs_repeat(o, m) && object_addressing(o, m, t) != 3u)
                    warnings.push_back("'" + o.name + "' tiles texture '" + t->name + "' (" + std::to_string(t->width) +
                                       "x" + std::to_string(t->height) +
                                       "), but the GPU repeats only power-of-two sizes: the edge texels stretch instead");
            }
            if (!o.script.empty() && seen.insert("s:" + o.script).second) {
                FILE *test = fopen(script_path(p, o.script).c_str(), "r");
                if (!test) { error = "object '" + o.name + "' uses missing script scripts\\" + o.script + ".tc"; return false; }
                fclose(test);
                scripts.push_back(o.script);
                if (!script_functions(p, o.script))
                    warnings.push_back("script '" + o.script + "' defines none of " + o.script + "_start, " + o.script +
                                       "_update or " + o.script + "_draw, so it does nothing");
            }
        }
        if (emitters > kMaxEmitters)
            warnings.push_back("a scene" + where + " has " + std::to_string(emitters) + " particle emitters; the runtime runs " +
                               std::to_string(kMaxEmitters) + " at once");
        if (st.controller == ControllerPath && keys < 2)
            warnings.push_back("the camera path controller" + where + " needs at least two camera key objects");
        if (st.controller == ControllerThird && !st.avatar.empty()) {
            bool found = false;
            for (auto &o : objects) if (o.name == st.avatar) found = true;
            if (!found) warnings.push_back("the avatar object '" + st.avatar + "'" + where + " does not exist");
        }
    }
    if ((int)textures.size() > kMaxImages) {
        error = "the project uses " + std::to_string(textures.size()) + " textures; the platform holds " +
                std::to_string(kMaxImages);
        return false;
    }
    // RAM for texture copies (texcache.tch): one transposed copy per texture,
    // and with fog four fog levels in both orientations.
    size_t copyTexels = 0;
    for (auto *t : textures) copyTexels += (size_t)t->width * t->height * (anyFog ? 9 : 1);

    FILE *f = fopen(out_path.c_str(), "w");
    if (!f) { error = "cannot write " + out_path; return false; }
    fprintf(f, "// %s.tc - generated by the MPC3D editor from %s.mpc3d.\n", p.name.c_str(), p.name.c_str());
    fprintf(f, "// Do not edit: the editor overwrites this file. Edit the scenes or scripts/.\n\n");
    fprintf(f, "// RAM for texture copies (transposed%s), sized for this project's textures.\n", anyFog ? " and fog" : "");
    fprintf(f, "#define ENG_TEXTURE_COPY_TEXELS %zu\n", std::max<size_t>(copyTexels, 1));
    fprintf(f, "#include \"engine.tch\"\n#include \"game.tch\"\n\n");

    for (auto *t : textures) {
        fprintf(f, "// Texture %s: %dx%d RGB565 (%s)\n", t->name.c_str(), t->width, t->height, t->source.c_str());
        fprintf(f, "unsigned short tex_%s[%d] = {", t->name.c_str(), t->width * t->height);
        for (size_t i = 0; i < t->pixels.size(); ++i)
            fprintf(f, "%s0x%04x%s", i % 16 ? " " : "\n    ", t->pixels[i], i + 1 < t->pixels.size() ? "," : "");
        fprintf(f, "\n};\n\n");
    }
    for (auto *m : meshes) {
        fprintf(f, "// Mesh %s: %d vertices, %d triangles (%s)\n", m->name.c_str(), m->vertex_count(),
                m->triangle_count(), m->source.c_str());
        fprintf(f, "float mesh_%s_p[%zu] = {", m->name.c_str(), m->positions.size());
        write_floats(f, m->positions, 6);
        fprintf(f, "\n};\nfloat mesh_%s_t[%zu] = {", m->name.c_str(), m->uvs.size());
        write_floats(f, m->uvs, 8);
        fprintf(f, "\n};\nunsigned short mesh_%s_i[%zu] = {", m->name.c_str(), m->indices.size());
        for (size_t i = 0; i < m->indices.size(); ++i)
            fprintf(f, "%s%u%s", i % 12 ? " " : "\n    ", m->indices[i], i + 1 < m->indices.size() ? "," : "");
        fprintf(f, "\n};\n");
        if (smoothMeshes.count(m->name) && m->normals.size() == m->positions.size()) {
            fprintf(f, "float mesh_%s_n[%zu] = {", m->name.c_str(), m->normals.size());
            write_floats(f, m->normals, 6);
            fprintf(f, "\n};\n");
        }
        fprintf(f, "\n");
    }

    if (!scripts.empty()) {
        fprintf(f, "// Scripts\n");
        for (auto &s : scripts) fprintf(f, "#include \"scripts/%s.tc\"\n", s.c_str());
        fprintf(f, "\n");
    }
    for (auto *t : textures) fprintf(f, "int img_%s;\n", t->name.c_str());
    fprintf(f, "\n");

    for (int si = 0; si < sceneCount; ++si) {
        const auto &objects = scene_objects(p, si);
        const SceneSettings &st = scene_settings(p, si);
        // Collision data: hull vertices and planes, triangle meshes with their grids.
        std::vector<std::vector<RuntimeShape>> objectShapes(objects.size());
        std::vector<std::vector<GridMesh>> objectGrids(objects.size());
        for (size_t oi = 0; oi < objects.size(); ++oi) {
            const SceneObject &o = objects[oi];
            std::string note;
            collider_shapes(proj, o, objectShapes[oi], note);
            if (!note.empty()) warnings.push_back("'" + o.name + "' collider: " + note);
            for (size_t k = 0; k < objectShapes[oi].size(); ++k) {
                const RuntimeShape &r = objectShapes[oi][k];
                std::string id = "s" + std::to_string(si) + "_" + o.name + "_" + std::to_string(k);
                const char *n = id.c_str();
                if (r.type == 4) {
                    fprintf(f, "float colv_%s[%zu] = {", n, r.verts.size());
                    write_floats(f, r.verts, 6);
                    fprintf(f, "\n};\nfloat colp_%s[%zu] = {", n, r.planes.size());
                    write_floats(f, r.planes, 8);
                    fprintf(f, "\n};\n");
                } else if (r.type == 5) {
                    objectGrids[oi].emplace_back();
                    GridMesh &g = objectGrids[oi].back();
                    build_grid(r.verts, r.tris, g);
                    if (g.list.empty() || g.tris.empty()) continue;
                    fprintf(f, "float colmv_%s[%zu] = {", n, g.verts.size());
                    write_floats(f, g.verts, 6);
                    fprintf(f, "\n};\nunsigned short colmt_%s[%zu] = {", n, g.tris.size());
                    for (size_t i = 0; i < g.tris.size(); ++i)
                        fprintf(f, "%s%u%s", i % 12 ? " " : "\n    ", g.tris[i], i + 1 < g.tris.size() ? "," : "");
                    fprintf(f, "\n};\nunsigned colms_%s[%zu] = {", n, g.starts.size());
                    for (size_t i = 0; i < g.starts.size(); ++i)
                        fprintf(f, "%s%uu%s", i % 12 ? " " : "\n    ", g.starts[i], i + 1 < g.starts.size() ? "," : "");
                    fprintf(f, "\n};\nunsigned short colml_%s[%zu] = {", n, g.list.size());
                    for (size_t i = 0; i < g.list.size(); ++i)
                        fprintf(f, "%s%u%s", i % 12 ? " " : "\n    ", g.list[i], i + 1 < g.list.size() ? "," : "");
                    fprintf(f, "\n};\nstruct ColMesh colm_%s;\n", n);
                }
            }
        }

        std::string sceneName = si < (int)p.scenes.size() ? p.scenes[si].name : "main";
        fprintf(f, "\n// Scene %d: %s\nvoid scene_%d(void) {\n", si, sceneName.c_str(), si);
        unsigned sky = color_rgb(st.sky);
        fprintf(f, "    gameSky = 0x%06xu;\n", sky);
        if (st.fog) fprintf(f, "    eng_set_fog(0x%06xu, %s, %s);\n", sky, flit(st.fog_start).c_str(), flit(st.fog_end).c_str());
        if (st.sky_gradient) fprintf(f, "    eng_set_sky(1, 0x%06xu, 0x%06xu);\n", sky, color_rgb(st.sky_top));
        fprintf(f, "    engAmbient = %s;\n", flit(st.ambient).c_str());
        fprintf(f, "    eng_set_light(%s, %s, %s);\n", flit(st.light[0]).c_str(), flit(st.light[1]).c_str(), flit(st.light[2]).c_str());
        fprintf(f, "    gameCamera.x = %s; gameCamera.y = %s; gameCamera.z = %s;\n", flit(st.player_pos[0]).c_str(),
                flit(st.player_pos[1]).c_str(), flit(st.player_pos[2]).c_str());
        fprintf(f, "    gameCamera.yaw = %s; gameCamera.pitch = %s; gameCamera.fov = %s;\n",
                flit(st.player_yaw * kDegrees).c_str(), flit(st.player_pitch * kDegrees).c_str(), flit(st.fov * kDegrees).c_str());
        if (st.fog) fprintf(f, "    gameCamera.far_z = %s;\n", flit(std::max(st.fog_end + 1.0f, 10.0f)).c_str());
        fprintf(f, "    gameController = %d;\n", st.controller);
        fprintf(f, "    gameMoveSpeed = %s;\n", flit(st.move_speed).c_str());
        fprintf(f, "    gameEyeHeight = %s;\n", flit(st.player_pos[1]).c_str());
        fprintf(f, "    gameShowFps = %d;\n", st.show_fps ? 1 : 0);
        fprintf(f, "    gameMouseLook = %d;\n", st.mouse_look ? 1 : 0);
        fprintf(f, "    gamePlayerCollides = %d;\n", st.player_collides ? 1 : 0);
        fprintf(f, "    gamePlayerHeight = %s; gamePlayerRadius = %s; gamePlayerEye = %s;\n", flit(st.player_height).c_str(),
                flit(st.player_radius).c_str(), flit(st.player_eye).c_str());
        fprintf(f, "    gameJumpSpeed = %s; gameGravity = %s; gameStepHeight = %s;\n", flit(st.jump_speed).c_str(),
                flit(st.gravity).c_str(), flit(st.step_height).c_str());
        fprintf(f, "    gameMaxSlopeCos = %s;\n", flit(std::cos(std::clamp(st.max_slope, 1.0f, 89.0f) * kDegrees)).c_str());
        fprintf(f, "    gameThirdDistance = %s; gameThirdHeight = %s;\n\n", flit(st.third_distance).c_str(),
                flit(st.third_height).c_str());

        fprintf(f, "    struct GameObject *o;\n");
        for (size_t oi = 0; oi < objects.size(); ++oi) {
            const SceneObject &o = objects[oi];
            MeshAsset *m = proj.find_mesh(o.mesh);
            TextureAsset *t = o.texture.empty() ? nullptr : proj.find_texture(o.texture);
            fprintf(f, "\n    o = game_add(%s);\n", c_string(o.name).c_str());
            fprintf(f, "    o->x = %s; o->y = %s; o->z = %s;\n", flit(o.pos[0]).c_str(), flit(o.pos[1]).c_str(), flit(o.pos[2]).c_str());
            fprintf(f, "    o->yaw = %s; o->pitch = %s; o->roll = %s;\n", flit(o.rot[0] * kDegrees).c_str(),
                    flit(o.rot[1] * kDegrees).c_str(), flit(o.rot[2] * kDegrees).c_str());
            fprintf(f, "    o->sx = %s; o->sy = %s; o->sz = %s;\n", flit(o.scale[0]).c_str(), flit(o.scale[1]).c_str(), flit(o.scale[2]).c_str());
            fprintf(f, "    o->visible = %d;\n", (o.visible && o.behaviour != BehaviourCameraKey) ? 1 : 0);
            if (draws_mesh(o) && m) {
                fprintf(f, "    o->mesh.vertex_count = %d; o->mesh.triangle_count = %d;\n", m->vertex_count(), m->triangle_count());
                fprintf(f, "    o->mesh.positions = mesh_%s_p; o->mesh.uvs = mesh_%s_t; o->mesh.indices = mesh_%s_i;\n",
                        m->name.c_str(), m->name.c_str(), m->name.c_str());
                if (o.smooth && o.lit && smoothMeshes.count(m->name) && m->normals.size() == m->positions.size())
                    fprintf(f, "    o->mesh.normals = mesh_%s_n;\n", m->name.c_str());
            }
            fprintf(f, "    o->mesh.rgb = 0x%06xu; o->mesh.lit = %d; o->mesh.cull = %d;\n", object_rgb(o), o.lit ? 1 : 0, o.cull ? 1 : 0);
            if (t) {
                fprintf(f, "    o->mesh.image = img_%s; o->mesh.shade = PF_SHADE_TEXTURE_FLAT; o->mesh.addressing = %uu;\n",
                        t->name.c_str(), draws_mesh(o) ? object_addressing(o, m, t) : 0u);
                fprintf(f, "    o->mesh.uv_scale_u = %s; o->mesh.uv_scale_v = %s;\n",
                        flit((float)t->width * o.tiling[0]).c_str(), flit((float)t->height * o.tiling[1]).c_str());
                if (t->keyed) fprintf(f, "    o->mesh.flags |= PF_COLOR_KEY; o->mesh.key = 0x%04xu;\n", kKey565);
            }
            if (o.billboard) fprintf(f, "    o->billboard = %d;\n", o.billboard);
            for (int i = 0; i < 4; ++i)
                if (o.params[i] != 0.0f) {
                    float v = o.params[i];
                    // Angles and angular speeds are entered in degrees.
                    if (o.behaviour == BehaviourSpin && i < 3) v *= kDegrees;
                    if (o.behaviour == BehaviourBob && i == 1) v *= kDegrees;
                    fprintf(f, "    o->param[%d] = %s;\n", i, flit(v).c_str());
                }
            if (!o.script.empty()) {
                unsigned fns = script_functions(p, o.script);
                const char *s = o.script.c_str();
                if (fns & 1) fprintf(f, "    o->start = %s_start;\n", s);
                if (fns & 2) fprintf(f, "    o->update = %s_update;\n", s);
                if (fns & 4) fprintf(f, "    o->draw = %s_draw;\n", s);
                if (fns & 8) fprintf(f, "    o->touch = %s_touch;\n", s);
                if (fns & 16) fprintf(f, "    o->untouch = %s_untouch;\n", s);
            } else if (o.behaviour == BehaviourSpin) {
                fprintf(f, "    o->update = game_spin_update;\n");
            } else if (o.behaviour == BehaviourBob) {
                fprintf(f, "    o->start = game_bob_start; o->update = game_bob_update;\n");
            } else if (o.behaviour == BehaviourParticles) {
                fprintf(f, "    o->start = game_emitter_start; o->update = game_emitter_update;\n");
            }
            // The collider.
            const auto &shapes = objectShapes[oi];
            if (!shapes.empty()) {
                fprintf(f, "    game_collider_begin(o, %s);\n", o.trigger ? "GAME_TRIGGER" : "GAME_SOLID");
                size_t grid = 0;
                for (size_t k = 0; k < shapes.size(); ++k) {
                    const RuntimeShape &r = shapes[k];
                    std::string id = "s" + std::to_string(si) + "_" + o.name + "_" + std::to_string(k);
                    const char *n = id.c_str();
                    if (r.type == 1) {
                        fprintf(f, "    game_collider_sphere(o, %s, %s, %s, %s);\n", flit(r.c[0]).c_str(), flit(r.c[1]).c_str(),
                                flit(r.c[2]).c_str(), flit(r.h[0]).c_str());
                    } else if (r.type == 2) {
                        fprintf(f, "    game_collider_box(o, %s, %s, %s, %s, %s, %s);\n", flit(r.c[0]).c_str(), flit(r.c[1]).c_str(),
                                flit(r.c[2]).c_str(), flit(r.h[0]).c_str(), flit(r.h[1]).c_str(), flit(r.h[2]).c_str());
                    } else if (r.type == 3) {
                        fprintf(f, "    game_collider_capsule(o, %s, %s, %s, %s, %s);\n", flit(r.c[0]).c_str(), flit(r.c[1]).c_str(),
                                flit(r.c[2]).c_str(), flit(r.h[0]).c_str(), flit(r.h[1]).c_str());
                    } else if (r.type == 4) {
                        fprintf(f, "    game_collider_hull(o, colv_%s, %zu, colp_%s, %zu);\n", n, r.verts.size() / 3, n,
                                r.planes.size() / 4);
                    } else if (r.type == 5) {
                        const GridMesh &g = objectGrids[oi][grid++];
                        if (g.list.empty() || g.tris.empty()) continue;
                        fprintf(f, "    colm_%s.vertex_count = %zu; colm_%s.vertices = colmv_%s;\n", n, g.verts.size() / 3, n, n);
                        fprintf(f, "    colm_%s.triangle_count = %zu; colm_%s.triangles = colmt_%s;\n", n, g.tris.size() / 3, n, n);
                        for (int a = 0; a < 3; ++a)
                            fprintf(f, "    colm_%s.bmin[%d] = %s; colm_%s.bmax[%d] = %s;\n", n, a, flit(g.bmin[a]).c_str(),
                                    n, a, flit(g.bmax[a]).c_str());
                        fprintf(f, "    colm_%s.cell = %s; colm_%s.nx = %d; colm_%s.ny = %d; colm_%s.nz = %d;\n", n,
                                flit(g.cell).c_str(), n, g.nx, n, g.ny, n, g.nz);
                        fprintf(f, "    colm_%s.cell_start = colms_%s; colm_%s.cell_tris = colml_%s;\n", n, n, n, n);
                        fprintf(f, "    game_collider_mesh(o, &colm_%s);\n", n);
                    }
                }
                fprintf(f, "    game_collider_end(o);\n");
                if (!o.script.empty() || (o.behaviour != BehaviourNone && o.behaviour != BehaviourCameraKey) || o.is_template)
                    fprintf(f, "    o->col_dynamic = 1;\n");
            }
            if (o.is_template) fprintf(f, "    game_make_template(o);\n");
        }

        // The third-person avatar and the camera path.
        if (!st.avatar.empty()) fprintf(f, "\n    gamePlayerAvatar = game_find(%s);\n", c_string(st.avatar).c_str());
        std::vector<const SceneObject *> keys;
        for (auto &o : objects) if (o.behaviour == BehaviourCameraKey) keys.push_back(&o);
        std::stable_sort(keys.begin(), keys.end(), [](const SceneObject *a, const SceneObject *b) { return a->params[0] < b->params[0]; });
        if (!keys.empty()) fprintf(f, "\n    // Camera path: the camera key objects in order.\n");
        for (auto *k : keys)
            fprintf(f, "    game_camera_path_add(%s, %s, %s, %s, %s, %s);\n", flit(k->pos[0]).c_str(), flit(k->pos[1]).c_str(),
                    flit(k->pos[2]).c_str(), flit(k->rot[0] * kDegrees).c_str(), flit(k->rot[1] * kDegrees).c_str(),
                    flit(k->params[1] > 0.0f ? k->params[1] : 2.0f).c_str());
        if (st.controller == ControllerPath && keys.size() >= 2)
            fprintf(f, "    game_camera_path_play(%d, %d);\n", st.path_loop ? 1 : 0, st.path_then);
        fprintf(f, "}\n");
    }

    fprintf(f, "\nvoid game_setup(void) {\n");
    for (auto *t : textures)
        fprintf(f, "    img_%s = eng_texture_create(tex_%s, %d, %d);\n", t->name.c_str(), t->name.c_str(), t->width, t->height);
    if (!textures.empty())
        fprintf(f, "    eng_texture_preload_all();   // Upload what fits now, not in frame 1\n");
    for (int si = 0; si < sceneCount; ++si) {
        std::string sceneName = si < (int)p.scenes.size() ? p.scenes[si].name : "main";
        fprintf(f, "    game_add_scene(%s, scene_%d);\n", c_string(sceneName).c_str(), si);
    }
    fprintf(f, "}\n\nint main(void) { return game_main(); }\n");
    bool ok = !ferror(f);
    fclose(f);
    if (!ok) { error = "cannot write " + out_path; return false; }
    return true;
}
