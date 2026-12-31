// The pose arithmetic follows Valve's StudioModelRenderer.cpp: angles of each bone are unpacked at two frames,
// become quaternions, are mixed, and are chained from parent to child.
#include "figure.h"
#include "records.h"
#include "world.h"
#include "../core/assets.h"
#include "../core/trace.h"
#include "../platform/plat.h"
#include <math.h>
#include <string.h>
#include <strings.h>

enum { FILES = 224, SHEETS = 48, LARGEST_SHEET = 256 * 128 * 5 / 2, MAX_BONES = 128, MAX_CORNERS = 512 };
enum { ANGLES = 1024 };                 // steps in the sine table

Figure figures[MAX_FIGURES];
int figure_count;
struct FigureStats figure_stats;

static struct { char name[28]; const FigureFile *head; int16_t sheet; uint8_t no_sheet; } files[FILES];
static struct { uint32_t base, bytes, used; int16_t file; uint8_t ready; } sheets[SHEETS];  // textures in graphics memory; free when bytes is 0
static uint32_t staged[LARGEST_SHEET / 4];      // one texture on its way from the card to graphics memory
static int staged_sheet = -1;
static int file_count;
static uint32_t now = 2;

HL_FAST float figure_bone[MAX_BONES][3][4];
HL_FAST float figure_sine[ANGLES + 1];
typedef struct { ScreenVert at; ViewVert view; uint32_t color; int out; } Corner;
static Corner corners[MAX_CORNERS];

#define TABLE(head, type, at) ((const type *)((const uint8_t *)(head) + (head)->at))

static const FigureFile *head_of(const char *name) {
    char path[48];
    strcpy(path, "models/");
    strcat(strcat(path, name), ".hlm");
    const FigureFile *h = asset_find(path, NULL);
    return h && (memcmp(h->magic, "HLMD", 4) || h->version != 1 || h->bones > MAX_BONES || !h->sequences || !h->levels ||
                 (uint32_t)h->width * h->height * 5 / 2 > LARGEST_SHEET) ? NULL : h;
}

int figure_find(const char *model) {
    char name[28];
    const char *from = strrchr(model, '/');
    from = from ? from + 1 : model;
    int n = 0;
    while (from[n] && from[n] != '.' && n < (int)sizeof name - 1) { name[n] = from[n]; ++n; }
    name[n] = 0;
    for (int i = 0; i < file_count; ++i) if (!strcasecmp(files[i].name, name)) return files[i].head ? i : -1;
    if (file_count == FILES) return -1;
    if (!file_count) for (int i = 0; i <= ANGLES; ++i) figure_sine[i] = sinf((float)i * (6.28318531f / ANGLES));
    int i = file_count++;
    strcpy(files[i].name, name);
    files[i].head = head_of(name);
    files[i].sheet = -1;
    return files[i].head ? i : -1;
}

int figure_variants(int file) {
    const FigureFile *h = files[file].head;
    const FigurePart *part = TABLE(h, FigurePart, parts_at);
    uint32_t n = 1;
    for (uint32_t i = 0; i < h->parts; ++i) n *= part[i].count;
    return (int)n;
}

void figure_new_map(void) {
    figure_count = 0;
    for (int i = 0; i < file_count; ++i) files[i].head = head_of(files[i].name);       // models of the map are elsewhere now, or gone
}

// ---- Textures in graphics memory.

static int find_room(uint32_t bytes) {
    int spare = -1;
    for (int i = 0; i < SHEETS && spare < 0; ++i) if (!sheets[i].bytes) spare = i;
    for (;;) {
        // The lowest gap that is large enough.
        uint32_t at = VRAM_FIGURES;
        for (int moved = 1; moved;) {
            moved = 0;
            for (int i = 0; i < SHEETS; ++i)
                if (sheets[i].bytes && at < sheets[i].base + sheets[i].bytes && at + bytes > sheets[i].base) { at = sheets[i].base + sheets[i].bytes; moved = 1; }
        }
        if (spare >= 0 && at + bytes <= VRAM_FIGURES_END) {
            sheets[spare].base = at;
            sheets[spare].bytes = bytes;
            sheets[spare].ready = 0;
            return spare;
        }
        int old = -1;
        for (int i = 0; i < SHEETS; ++i)
            if (sheets[i].bytes && sheets[i].used + 1 < now && (old < 0 || sheets[i].used < sheets[old].used)) old = i;
        if (old < 0) return -1;
        if (sheets[old].file >= 0) files[sheets[old].file].sheet = -1;
        sheets[old].bytes = 0;
        spare = old;
    }
}

static void load_sheet(int file) {
    const FigureFile *h = files[file].head;
    uint32_t bytes = (uint32_t)h->width * h->height * 5 / 2;
    if (files[file].sheet >= 0) { sheets[files[file].sheet].used = now; return; }
    if (staged_sheet >= 0 || files[file].no_sheet) return;
    int sheet = find_room(bytes);
    if (sheet < 0) return;
    char path[48];
    strcpy(path, "/hl/models/");
    strcat(strcat(path, files[file].name), ".tex");
    ++figure_stats.reads;
    if (plat_file_read(path, staged, 0, bytes)) { sheets[sheet].bytes = 0; files[file].no_sheet = 1; return; }
    sheets[sheet].file = (int16_t)file;
    sheets[sheet].used = now;
    files[file].sheet = (int16_t)sheet;
    staged_sheet = sheet;
}

int figure_flush(void) {
    if (staged_sheet < 0) return 0;
    // The frame being drawn does not use it: find_room keeps the sheets of that one.
    int result = plat_upload_during_pass(sheets[staged_sheet].base, staged, sheets[staged_sheet].bytes);
    if (!result) sheets[staged_sheet].ready = 1;
    staged_sheet = -1;
    return result;
}

void figure_forget(void) {
    staged_sheet = -1;
    memset(sheets, 0, sizeof sheets);
    for (int i = 0; i < file_count; ++i) files[i].sheet = -1;
}

void figure_prepare(int all) {
    ++now;
    memset(&figure_stats, 0, sizeof figure_stats);
    // First mark every texture that is there, so that loading one does not drop another.
    for (int i = 0; i < figure_count; ++i) if (files[figures[i].file].sheet >= 0) sheets[files[figures[i].file].sheet].used = now;
    for (int i = 0; i < figure_count; ++i) {
        load_sheet(figures[i].file);
        if (all) figure_flush();
    }
}

// ---- Poses.

static inline float sine(float a) {
    float x = a * (ANGLES / 6.28318531f), low = floorf(x);
    int i = (int)low & (ANGLES - 1);
    return figure_sine[i] + (figure_sine[i + 1] - figure_sine[i]) * (x - low);
}
static inline float cosine(float a) { return sine(a + 1.57079633f); }

// The packed value at a frame, and the one after it.
static inline void values_at(const uint8_t *run, int frame, int more, float *a, float *b) {
    while (run[1] <= frame) { frame -= run[1]; run += 2 + 2 * run[0]; }
    int valid = run[0], total = run[1];
    const int16_t *v = (const int16_t *)(run + 2);
    *a = v[frame < valid ? frame : valid - 1];
    if (!more) *b = *a;
    else if (frame + 1 < total) *b = v[frame + 1 < valid ? frame + 1 : valid - 1];
    else *b = v[valid + 1];                         // the first value of the next run
}

static inline void quaternion(const float a[3], float q[4]) {
    float sr = sine(a[0] * 0.5f), cr = cosine(a[0] * 0.5f), sp = sine(a[1] * 0.5f), cp = cosine(a[1] * 0.5f);
    float sy = sine(a[2] * 0.5f), cy = cosine(a[2] * 0.5f);
    q[0] = sr * cp * cy - cr * sp * sy;
    q[1] = cr * sp * cy + sr * cp * sy;
    q[2] = cr * cp * sy - sr * sp * cy;
    q[3] = cr * cp * cy + sr * sp * sy;
}

// Between a and b, along the shorter way.
static inline void mix(const float a[4], const float b[4], float f, float out[4]) {
    float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3], g = dot < 0 ? -f : f, e = 1 - f, size = 0;
    for (int i = 0; i < 4; ++i) { out[i] = a[i] * e + b[i] * g; size += out[i] * out[i]; }
    size = 1.0f / sqrtf(size);
    for (int i = 0; i < 4; ++i) out[i] *= size;
}

typedef struct { float q[4], p[3]; } Joint;

HL_HOT static void unpack_pose(const FigureFile *h, const uint8_t *anim, int frame, float part, int more, const float *adjust, Joint *out) {
    const FigureBone *bone = TABLE(h, FigureBone, bones_at);
    for (uint32_t i = 0; i < h->bones; ++i, ++bone, ++out, anim += 12) {
        const uint16_t *offset = (const uint16_t *)anim;
        float a[2][3];
        int moves = 0;
        for (int k = 0; k < 6; ++k) {
            float base = bone->value[k] + (bone->control[k] >= 0 && bone->control[k] < (int)h->controls ? adjust[bone->control[k]] : 0), x = 0, y = 0;
            if (offset[k]) values_at(anim + offset[k], frame, more, &x, &y);
            if (k < 3) out->p[k] = base + (x + (y - x) * part) * bone->scale[k];
            else {
                a[0][k - 3] = base + x * bone->scale[k];
                a[1][k - 3] = base + y * bone->scale[k];
                moves |= x != y;
            }
        }
        quaternion(a[0], out->q);
        if (moves && part > 0) {
            float q[4];
            quaternion(a[1], q);
            mix(out->q, q, part, out->q);
        }
    }
}

static void adjustments(const FigureFile *h, const Figure *f, float *adjust) {
    const FigureControl *c = TABLE(h, FigureControl, controls_at);
    for (uint32_t i = 0; i < h->controls && i < 8; ++i, ++c) {
        float v = 0;
        if (c->index >= 0 && c->index < 4) {
            v = f->control[c->index];
            if (c->type & 0x8000) v = v * (360.0f / 256.0f) + c->start;       // all the way around
            else v = c->start + (c->end - c->start) * v * (1.0f / 255.0f);
        } else v = c->start + (c->end - c->start) * (float)f->mouth * (1.0f / 64);
        adjust[i] = c->type & 0x38 ? v * 0.0174532925f : v;
    }
}

HL_HOT __attribute__((noinline)) void figure_pose(const Figure *f) {
    const FigureFile *h = files[f->file].head;
    static Joint joint[2][MAX_BONES];
    const FigureSequence *s = TABLE(h, FigureSequence, sequences_at) + (f->sequence >= 0 && f->sequence < (int)h->sequences ? f->sequence : 0);
    const uint8_t *anim = (const uint8_t *)h + s->at;
    float adjust[8] = {0}, last = (float)(s->frames - 1), at = f->frame * last * (1.0f / 256.0f) + f->ahead * s->fps;
    if (s->frames <= 1 || !(at > 0)) at = 0;
    else if (s->loops) at -= floorf(at / last) * last;
    else if (at > last) at = last;
    int frame = (int)at, more = frame + 1 < s->frames;
    float part = more ? at - (float)frame : 0;
    adjustments(h, f, adjust);
    unpack_pose(h, anim, frame, part, more, adjust, joint[0]);
    if (s->blends > 1 && f->blend) {
        float share = (float)f->blend * (1.0f / 255.0f);
        unpack_pose(h, anim + 12 * h->bones, frame, part, more, adjust, joint[1]);
        for (uint32_t i = 0; i < h->bones; ++i) {
            mix(joint[0][i].q, joint[1][i].q, share, joint[0][i].q);
            for (int k = 0; k < 3; ++k) joint[0][i].p[k] += (joint[1][i].p[k] - joint[0][i].p[k]) * share;
        }
    }
    // The game moves the model itself, so the animation must not.
    if (s->motion_bone >= 0 && s->motion_bone < (int)h->bones)
        for (int k = 0; k < 3; ++k) if (s->motion >> k & 1) joint[0][s->motion_bone].p[k] = 0;

    float root[3][4], angles[3] = {-f->angles[0], f->angles[1], f->angles[2]};
    turn_matrix(angles, f->origin, root);
    const FigureBone *bone = TABLE(h, FigureBone, bones_at);
    for (uint32_t i = 0; i < h->bones; ++i) {
        const float *q = joint[0][i].q, *p = joint[0][i].p, (*up)[4] = bone[i].parent < 0 ? root : figure_bone[bone[i].parent];
        float x = q[0] * 2, y = q[1] * 2, z = q[2] * 2;
        float m[3][3] = {{1 - q[1] * y - q[2] * z, q[0] * y - q[3] * z, q[0] * z + q[3] * y},
                         {q[0] * y + q[3] * z, 1 - q[0] * x - q[2] * z, q[1] * z - q[3] * x},
                         {q[0] * z - q[3] * y, q[1] * z + q[3] * x, 1 - q[0] * x - q[1] * y}};
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) figure_bone[i][r][c] = up[r][0] * m[0][c] + up[r][1] * m[1][c] + up[r][2] * m[2][c];
            figure_bone[i][r][3] = up[r][0] * p[0] + up[r][1] * p[1] + up[r][2] * p[2] + up[r][3];
        }
    }
}

// ---- Drawing.

static inline uint32_t scaled(uint32_t rgb, int by) {       // by: 0 to 256
    return ((rgb & 0xff00ff) * (uint32_t)by >> 8 & 0xff00ff) | ((rgb & 0xff00) * (uint32_t)by >> 8 & 0xff00);
}

HL_HOT static void draw_mesh(const FigureFile *h, const FigureMesh *mesh, const Figure *f, GpuTexture *tex, int smooth) {
    static const float sun[3] = {0.28f, 0.37f, 0.885f};     // light comes from above and a little from the side
    const FigureVertex *v = TABLE(h, FigureVertex, vertices_at) + mesh->vertex;
    const FigureTriangle *t = TABLE(h, FigureTriangle, triangles_at) + mesh->triangle;
    if (mesh->vertices > MAX_CORNERS) return;
    const SkinShift *shift = f->skin > 0 && f->skin < h->skins ? TABLE(h, SkinShift, skins_at) + f->skin * h->skin_refs : NULL;
    for (int i = 0; i < mesh->vertices; ++i, ++v) {
        float (*m)[4] = figure_bone[v->bone], p[3], at[3];
        for (int k = 0; k < 3; ++k) p[k] = (float)v->p[k] * h->scale;
        for (int k = 0; k < 3; ++k) at[k] = m[k][0] * p[0] + m[k][1] * p[1] + m[k][2] * p[2] + m[k][3];
        float lit = 0;
        for (int k = 0; k < 3; ++k) lit += sun[k] * (m[k][0] * (float)v->n[0] + m[k][1] * (float)v->n[1] + m[k][2] * (float)v->n[2]);
        corners[i].color = f->mix == MIX_ADD ? gray_of(f->amount) : scaled(f->light, (int)(168.0f + lit * (lit > 0 ? 88.0f / 127 : 64.0f / 127)));
        corners[i].out = world_corner(at, &corners[i].view, &corners[i].at);
        if (f->held) corners[i].at.z *= 0.05f;
    }
    for (int i = 0; i < mesh->triangles; ++i, ++t) {
        const Corner *c[3] = {&corners[t->v[0]], &corners[t->v[1]], &corners[t->v[2]]};
        if (c[0]->out & c[1]->out & c[2]->out) continue;
        ScreenVert s[MAX_POLY];
        int count = 3;
        if (c[0]->out | c[1]->out | c[2]->out) {
            ViewVert in[3];
            for (int k = 0; k < 3; ++k) { in[k] = c[k]->view; in[k].s = t->st[k][0]; in[k].t = t->st[k][1]; }
            if (!(count = world_cut(in, 3, s))) continue;
            if (f->held) for (int k = 0; k < count; ++k) s[k].z *= 0.05f;
        } else for (int k = 0; k < 3; ++k) { s[k] = c[k]->at; s[k].s = t->st[k][0]; s[k].t = t->st[k][1]; }
        if ((s[1].x - s[0].x) * (s[2].y - s[0].y) - (s[1].y - s[0].y) * (s[2].x - s[0].x) <= 0) continue;     // its back
        // The middle of the three colors, for triangles drawn in one shade.
        uint32_t even = 0;
        for (int k = 0; k < 24; k += 8) even |= (((c[0]->color >> k & 255) + (c[1]->color >> k & 255) + (c[2]->color >> k & 255)) * 85 >> 8) << k;
        if (tex) {
            if (shift) for (int k = 0; k < count; ++k) { s[k].s += shift[t->ref].s; s[k].t += shift[t->ref].t; }
            tex->keyed = t->holes;
            uint32_t colors[3] = {c[0]->color, c[1]->color, c[2]->color};
            if (rec_polygon(s, count, tex, even, smooth && count == 3 ? colors : 0)) continue;
        }
        uint32_t flat = t->flat, rgb = 0;
        uint32_t of[3] = {(flat >> 11) * 255 / 31, (flat >> 5 & 63) * 255 / 63, (flat & 31) * 255 / 31};
        for (int k = 0; k < 3; ++k) rgb |= (of[k] * (even >> 8 * k & 255) >> 8) << 8 * k;
        rec_polygon(s, count, 0, rgb, 0);
    }
}

void figure_draw(const Figure *f) {
    const FigureFile *h = files[f->file].head;
    uint32_t start = plat_micros(), before = frame_stats.triangles;
    figure_pose(f);

    // How tall it is on screen decides how much detail to draw. Things smaller than a person count as one.
    ViewVert view;
    ScreenVert at;
    world_corner(f->origin, &view, &at);
    float tall = (f->size > 4 ? f->size * 16.0f : 72.0f) * (SCREEN_W / 2) / (view.w > 8 ? view.w : 8);
    int level = f->held || tall > 170 ? 0 : tall > 60 ? 1 : 2;
    if (level >= h->levels) level = h->levels - 1;
    GpuTexture tex, *with = NULL;
    int sheet = files[f->file].sheet;
    if (level < 2 && sheet >= 0 && sheets[sheet].ready) {
        int half = level > 0;
        uint32_t full = (uint32_t)h->width * h->height * 2;
        tex = (GpuTexture){.base = sheets[sheet].base + (half ? full : 0), .width = h->width >> half, .height = h->height >> half,
                           .pitch = (uint16_t)((h->width >> half) * 2), .s_scale = half ? 1.0f / 32 : 1.0f / 16, .t_scale = half ? 1.0f / 32 : 1.0f / 16,
                           .s_max = (float)(h->width >> half), .t_max = (float)(h->height >> half)};
        with = &tex;
    }
    rec_all_visible();
    // One that fades hides its own far side; added light does not.
    rec_blend(f->mix == MIX_ADD ? BLEND_ADD : f->mix == MIX_OVER ? blend_over(f->amount) | BLEND_KEEPS_DEPTH : 0);
    const FigurePart *part = TABLE(h, FigurePart, parts_at);
    for (uint32_t i = 0; i < h->parts; ++i, ++part) {
        if (!part->count) continue;
        uint32_t model = part->first + (part->base ? (uint32_t)f->body / part->base % part->count : 0);
        draw_mesh(h, TABLE(h, FigureMesh, meshes_at) + (uint32_t)level * h->models + model, f, with, level == 0 && f->mix != MIX_ADD);
    }
    rec_blend(0);
    ++figure_stats.drawn;
    figure_stats.triangles += (int)(frame_stats.triangles - before);
    figure_stats.us += plat_micros() - start;
}
