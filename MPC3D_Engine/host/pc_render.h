#ifndef MPC3D_PC_RENDER_H
#define MPC3D_PC_RENDER_H

// pc_render.c - the OpenGL implementation of the platform's drawing calls
// (pf_image_create, pf_triangle, pf_rect) into a 640x480 RGB565-style render
// target. Used by the PC player (platform_pc.c) and by the editor's scene view.
// Needs a current OpenGL 3.3 context; it sets all the GL state it uses.

#ifdef __cplusplus
extern "C" {
#endif

void *pcr_gl_proc(const char *name);
// Loads GL entry points and creates the shader and render target. Returns 1.
int pcr_init(void);
// Starts drawing into the render target, cleared to rgb (0xBBGGRR).
void pcr_begin(unsigned rgb);
// Flushes queued triangles. The frame is then in pcr_color_texture().
void pcr_end(void);
unsigned pcr_color_texture(void);
unsigned pcr_framebuffer(void);
// Reads the 640x480 frame, bottom row first, as RGBA bytes.
void pcr_read_rgba(unsigned char *rgba);
// Replaces an image's pixels (and size). Returns 1, or 0 for a bad handle.
int pcr_image_update(int image, const unsigned short *pixels, int width, int height);
// Deletes every image; handles start from 0 again.
void pcr_images_reset(void);
// Triangles queued and rejected since pcr_begin.
unsigned pcr_queued(void);
unsigned pcr_rejected(void);
// Estimated Nano GPU time of the frame (ms), its records and tile references.
double pcr_gpu_ms(void);
unsigned pcr_gpu_records(void);
unsigned pcr_gpu_refs(void);
unsigned pcr_gpu_exact(void);   // Planes the SDK sets up exactly (slow on the device)
void pcr_gpu_breakdown(void);   // Prints the estimate's parts
// Binds framebuffer `fbo` (0 = window) as the draw target; for presenting.
void pcr_blit_to(unsigned fbo, int x, int y, int width, int height);

#ifdef __cplusplus
}
#endif

#endif
