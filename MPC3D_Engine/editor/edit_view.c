// edit_view.c - the editor's scene view on the real engine core.
// Compiled as C with the same prelude and flags as the PC player.

#include <math.h>
#include "engine.tch"
#include "pc_render.h"
#include "edit_view.h"

// The parts of platform.tch the editor provides itself (drawing is pc_render.c).
int pf_init(void) { return 1; }
int pf_poll(void) { return PF_RUN; }
unsigned pf_millis(void) { return 0; }
unsigned pf_micros(void) { return 0; }
unsigned pf_random(void) { static unsigned x = 0x2545f491u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
int pf_key_down(unsigned key) { (void)key; return 0; }
float pf_sin(float x) { return sinf(x); }
float pf_cos(float x) { return cosf(x); }
float pf_sqrt(float x) { return sqrtf(x); }
void pf_frame_begin(uint rgb) { pcr_begin(rgb); }
int pf_frame_end(void) { pcr_end(); return 1; }

static struct EngCamera evCamera;
static float evRot[9];   // Camera to world

int ev_init(void) { return pcr_init(); }

void ev_begin(const struct EvCamera *camera, const struct EvLook *look) {
    eng_camera_default(&evCamera);
    evCamera.x = camera->x; evCamera.y = camera->y; evCamera.z = camera->z;
    evCamera.yaw = camera->yaw; evCamera.pitch = camera->pitch;
    evCamera.fov = camera->fov;
    evCamera.far_z = look->fog ? (look->fog_end + 1.0f > 10.0f ? look->fog_end + 1.0f : 10.0f) : 200.0f;
    engAmbient = look->ambient;
    eng_set_light(look->light[0], look->light[1], look->light[2]);
    if (look->fog) eng_set_fog(look->sky, look->fog_start, look->fog_end);
    else eng_set_fog(look->sky, 0.0f, 0.0f);
    eng_set_sky(look->sky_gradient, look->sky, look->sky_top);
    unsigned sky = look->sky;
    eng_camera_apply(&evCamera);
    // Camera to world: rotateY(yaw) * rotateX(pitch), the transpose of engView.
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) evRot[r * 3 + c] = engView[c * 4 + r];
    eng_frame_begin(sky);
}

int ev_draw(const struct EvDraw *d) {
    struct EngMesh m;
    eng_mesh_init(&m);
    m.vertex_count = d->vertex_count;
    m.positions = d->positions;
    m.uvs = d->uvs;
    m.triangle_count = d->triangle_count;
    m.indices = d->indices;
    m.image = d->image;
    m.shade = d->image >= 0 ? PF_SHADE_TEXTURE_FLAT : PF_SHADE_FLAT;
    if (d->image >= 0 && d->keyed) {
        m.flags |= PF_COLOR_KEY;
        m.key = EV_KEY565;
    }
    m.addressing = d->addressing;
    m.rgb = d->rgb;
    m.lit = d->lit;
    m.cull = d->cull;
    m.uv_scale_u = d->uv_scale_u;
    m.uv_scale_v = d->uv_scale_v;
    m.normals = d->lit ? d->normals : 0;
    return eng_draw_mesh(&m, d->model);
}

int ev_draw_billboard(int image, float x, float y, float z, float w, float h, unsigned rgb, int keyed, int upright) {
    return eng_draw_billboard(image, x, upright ? y + 0.5f * h : y, z, w, h, rgb, keyed ? EV_KEY565 : ENG_NO_KEY, upright);
}

void ev_end(void) { eng_frame_end(); }
unsigned ev_texture(void) { return pcr_color_texture(); }

unsigned ev_triangles(void) { return engStats.triangles; }
unsigned ev_accepted(void) { return engStats.accepted; }
double ev_gpu_ms(void) { return pcr_gpu_ms(); }

void ev_matrix(float *m, float x, float y, float z, float yaw, float pitch, float roll,
               float sx, float sy, float sz) {
    eng_matrix_trs(m, x, y, z, yaw, pitch, roll, sx, sy, sz);
}

int ev_project(const float *p, float *screen) {
    float x = engView[0] * p[0] + engView[1] * p[1] + engView[2] * p[2] + engView[3];
    float y = engView[4] * p[0] + engView[5] * p[1] + engView[6] * p[2] + engView[7];
    float z = engView[8] * p[0] + engView[9] * p[1] + engView[10] * p[2] + engView[11];
    if (z < engNear) return 0;
    screen[0] = (float)(PF_WIDTH / 2) + engFocal * x / z;
    screen[1] = (float)(PF_HEIGHT / 2) - engFocal * y / z;
    return 1;
}

void ev_ray(float sx, float sy, float *origin, float *direction) {
    float cx = (sx - (float)(PF_WIDTH / 2)) / engFocal;
    float cy = ((float)(PF_HEIGHT / 2) - sy) / engFocal;
    float cz = 1.0f;
    origin[0] = evCamera.x; origin[1] = evCamera.y; origin[2] = evCamera.z;
    for (int r = 0; r < 3; ++r)
        direction[r] = evRot[r * 3] * cx + evRot[r * 3 + 1] * cy + evRot[r * 3 + 2] * cz;
    float len = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
    for (int r = 0; r < 3; ++r) direction[r] /= len;
}

// Textures go through the engine's VRAM cache, as in the game.
int ev_image_create(const unsigned short *pixels, int width, int height) {
    return eng_texture_create(pixels, width, height);
}

int ev_image_update(int image, const unsigned short *pixels, int width, int height) {
    return eng_texture_update(image, pixels, width, height);
}

void ev_images_reset(void) {
    pcr_images_reset();
    eng_texture_reset_all();
}

void ev_images_preload(void) { eng_texture_preload_all(); }

void ev_vram(struct EvVram *v) {
    v->capacity = tcStats.capacity;
    v->used = tcStats.used;
    v->resident = tcStats.resident;
    v->loads = tcStats.loads;
    v->load_bytes = tcStats.load_bytes;
    v->total_evictions = tcStats.total_evictions;
    v->total_stalls = tcStats.total_stalls;
    v->misses = tcStats.misses;
}

unsigned ev_image_vram_bytes(int width, int height) {
    unsigned bytes = pf_image_bytes(width, height);
    return bytes < 64u ? 64u : bytes;   // A buddy block; image sizes are powers of two
}
