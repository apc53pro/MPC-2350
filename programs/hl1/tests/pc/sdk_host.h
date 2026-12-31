// The MPC-2350 draw SDK on the PC. Only its triangle setup is used: no GPU call is made.
#include <math.h>
typedef unsigned int uint;
int narm_gpu_submit(unsigned command, const unsigned *args, unsigned words);
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#include "../../../../sdk/narm_gpu_draw.tch"
#pragma GCC diagnostic pop

static uint32_t sdk_blend;              // as rec_blend takes it

static const uint32_t *sdk_triangle(const ScreenVert v[3], const GpuTexture *tex, uint32_t rgb, const uint32_t *colors) {
    struct GpuDrawVertex c[3];
    struct GpuDrawImage image = {0};
    gdCount = gdRecordWords = gdRefCount = 0;
    gdBack = gdFault = 0;
    for (int i = 0; i < 3; ++i) {
        c[i].x = gd_round_even(v[i].x * 16.0f); c[i].y = gd_round_even(v[i].y * 16.0f);
        c[i].z = (uint)(v[i].z * 4294966784.0f);
        c[i].rgb = colors ? colors[i] : 0;
        c[i].u = v[i].s; c[i].v = v[i].t; c[i].q = v[i].inv_w;
    }
    gpu_draw_set_blend(sdk_blend >> 29 & 3, sdk_blend >> 24 & 31);
    gpu_draw_set_added_color(sdk_blend & 0xffffff);
    if (tex) {
        image.base = tex->base; image.width = image.tex_width = tex->width; image.height = image.tex_height = tex->height;
        image.pitch = tex->pitch; image.texture = NARM_GPU_TEXTURE(tex->base, __builtin_ctz(tex->width), __builtin_ctz(tex->height)); image.generation = gdImageGeneration; image.epoch = gdAssetEpoch;
    }
    uint flags = NARM_GPU_COLOR_WRITE | NARM_GPU_DEPTH_TEST | (sdk_blend && !(sdk_blend & BLEND_KEEPS_DEPTH) ? 0 : NARM_GPU_DEPTH_WRITE) | (tex && tex->keyed ? NARM_GPU_COLOR_KEY : 0);
    uint shade = tex ? colors ? NARM_GPU_SHADE_TEXTURE_GOURAUD_MODULATE : NARM_GPU_SHADE_TEXTURE_FLAT_MODULATE : colors ? NARM_GPU_SHADE_GOURAUD : NARM_GPU_SHADE_FLAT;
    if (!gpu_draw_triangle_ex(&c[0], &c[1], &c[2], flags, shade, rgb, tex ? &image : 0, tex ? tex->repeat : 0, KEY_COLOR) || !gdCount)
        return NULL;
    return gd_record_at(gdRecordAt[0]);
}
