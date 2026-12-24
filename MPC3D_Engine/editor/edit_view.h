#ifndef MPC3D_EDIT_VIEW_H
#define MPC3D_EDIT_VIEW_H

// edit_view.c - the editor's scene view, drawn by the real engine
// (engine.tch) through pc_render.c, so it looks like the game.

#ifdef __cplusplus
extern "C" {
#endif

struct EvCamera {
    float x, y, z;
    float yaw, pitch;   // Radians
    float fov;          // Horizontal, radians
};

struct EvDraw {
    const float *positions;
    const float *uvs;            // 0..1 per texture; scaled by uv_scale
    int vertex_count;
    const unsigned short *indices;
    int triangle_count;
    int image;                   // pc_render image handle or -1
    unsigned rgb;                // 0xBBGGRR
    int lit;
    int cull;
    int keyed;                   // Draw texels equal to EV_KEY565 as transparent
    unsigned addressing;         // PF_CLAMP / PF_U_REPEAT | PF_V_REPEAT
    float uv_scale_u, uv_scale_v;
    float model[12];
    const float *normals;        // Smooth lighting, or 0
};

// The scene's look: sky, light, fog and the sky gradient (as the game sets them).
struct EvLook {
    unsigned sky;                // 0xBBGGRR (also the fog color and the gradient's horizon)
    float ambient;
    float light[3];
    int fog;
    float fog_start, fog_end;
    int sky_gradient;
    unsigned sky_top;            // 0xBBGGRR
};

#define EV_KEY565 0xF81Fu

int ev_init(void);
void ev_begin(const struct EvCamera *camera, const struct EvLook *look);
int ev_draw(const struct EvDraw *draw);
// A billboard of an image (or flat rgb with image -1), as the game draws one.
int ev_draw_billboard(int image, float x, float y, float z, float w, float h, unsigned rgb, int keyed, int upright);
void ev_end(void);
// The GL texture holding the last frame (bottom row first).
unsigned ev_texture(void);
// Triangles the engine considered / accepted in the last frame.
unsigned ev_triangles(void);
unsigned ev_accepted(void);
// Estimated MPC-2350 GPU time of the last scene frame (ms).
double ev_gpu_ms(void);
// Model matrix: translate, then yaw, pitch, roll (radians), then scale.
void ev_matrix(float *m, float x, float y, float z, float yaw, float pitch, float roll,
               float sx, float sy, float sz);
// World point to 640x480 screen pixels, with the current camera. Returns 0
// when the point is behind the near plane.
int ev_project(const float *world, float *screen);
// The world-space ray through screen pixel (sx, sy).
void ev_ray(float sx, float sy, float *origin, float *direction);
// The image handles of pc_render (create / replace).
int ev_image_create(const unsigned short *pixels, int width, int height);
int ev_image_update(int image, const unsigned short *pixels, int width, int height);
void ev_images_reset(void);
// Uploads registered textures while they fit (as a generated game does).
void ev_images_preload(void);

// The engine's VRAM texture cache, as the scene view uses it.
struct EvVram {
    unsigned capacity, used, resident;
    unsigned loads, load_bytes, misses;     // Last frame
    unsigned total_evictions, total_stalls;
};
void ev_vram(struct EvVram *v);
// GPU memory a texture of this size takes (padded, as placed by the cache).
unsigned ev_image_vram_bytes(int width, int height);

#ifdef __cplusplus
}
#endif

#endif
