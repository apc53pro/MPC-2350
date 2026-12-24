// pc_render.c - pf_image_create, pf_triangle and pf_rect with OpenGL 3.3.
//
// This implements the platform drawing API with PC hardware. It does not
// emulate the Nano GPU. To keep the preview faithful it:
//   - accepts and screen-clips triangles with the draw SDK's own rules
//     (narm_gpu_draw.tch: gpu_draw_triangle_ex, gd_tri_clip, gd_tri_emit), so
//     pf_triangle() returns 0 exactly where the device would drop a triangle;
//   - renders 640x480 at Q4-snapped positions, with a D24 depth buffer that is
//     linear in screen space like the GPU's depth plane;
//   - samples RGB565 texels nearest with the GPU's clamp/repeat, color key and
//     modulate rounding, and writes an RGB565 framebuffer.
// Not modeled: GPU edge rules and plane rounding (edge pixels may differ),
// timing and performance, and upload/record limits.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.tch"
#include "pc_render.h"

// ---- OpenGL 3.3 entry points ------------------------------------------------

typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;

#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_ARRAY_BUFFER 0x8892
#define GL_STREAM_DRAW 0x88E0
#define GL_FRAMEBUFFER 0x8D40
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_RENDERBUFFER 0x8D41
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_DEPTH_COMPONENT24 0x81A6
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_R16UI 0x8234
#define GL_RED_INTEGER 0x8D94
#define GL_RGBA8_ 0x8058
#define GL_TEXTURE0 0x84C0

#define PC_GL_LIST(X) \
    X(GLuint, glCreateShader, (GLenum type)) \
    X(void, glShaderSource, (GLuint shader, GLsizei count, const GLchar *const *text, const GLint *length)) \
    X(void, glCompileShader, (GLuint shader)) \
    X(void, glGetShaderiv, (GLuint shader, GLenum name, GLint *value)) \
    X(void, glGetShaderInfoLog, (GLuint shader, GLsizei size, GLsizei *length, GLchar *log)) \
    X(GLuint, glCreateProgram, (void)) \
    X(void, glAttachShader, (GLuint program, GLuint shader)) \
    X(void, glLinkProgram, (GLuint program)) \
    X(void, glGetProgramiv, (GLuint program, GLenum name, GLint *value)) \
    X(void, glGetProgramInfoLog, (GLuint program, GLsizei size, GLsizei *length, GLchar *log)) \
    X(void, glUseProgram, (GLuint program)) \
    X(GLint, glGetUniformLocation, (GLuint program, const GLchar *name)) \
    X(void, glUniform1i, (GLint location, GLint value)) \
    X(void, glUniform2i, (GLint location, GLint x, GLint y)) \
    X(void, glGenVertexArrays, (GLsizei count, GLuint *arrays)) \
    X(void, glBindVertexArray, (GLuint array)) \
    X(void, glGenBuffers, (GLsizei count, GLuint *buffers)) \
    X(void, glBindBuffer, (GLenum target, GLuint buffer)) \
    X(void, glBufferData, (GLenum target, GLsizeiptr size, const void *data, GLenum usage)) \
    X(void, glVertexAttribPointer, (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *offset)) \
    X(void, glVertexAttribIPointer, (GLuint index, GLint size, GLenum type, GLsizei stride, const void *offset)) \
    X(void, glEnableVertexAttribArray, (GLuint index)) \
    X(void, glGenFramebuffers, (GLsizei count, GLuint *framebuffers)) \
    X(void, glBindFramebuffer, (GLenum target, GLuint framebuffer)) \
    X(void, glFramebufferTexture2D, (GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level)) \
    X(void, glFramebufferRenderbuffer, (GLenum target, GLenum attachment, GLenum rbtarget, GLuint renderbuffer)) \
    X(void, glGenRenderbuffers, (GLsizei count, GLuint *renderbuffers)) \
    X(void, glBindRenderbuffer, (GLenum target, GLuint renderbuffer)) \
    X(void, glRenderbufferStorage, (GLenum target, GLenum format, GLsizei width, GLsizei height)) \
    X(GLenum, glCheckFramebufferStatus, (GLenum target)) \
    X(void, glBlitFramebuffer, (GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter)) \
    X(void, glActiveTexture, (GLenum texture))

#define PC_GL_DECLARE(ret, name, args) typedef ret (APIENTRY *PFN_##name) args; static PFN_##name name##_;
PC_GL_LIST(PC_GL_DECLARE)

void *pcr_gl_proc(const char *name) {
    void *p = (void *)wglGetProcAddress(name);
    if (p == 0 || p == (void *)1 || p == (void *)2 || p == (void *)3 || p == (void *)-1) {
        HMODULE gl = GetModuleHandleA("opengl32.dll");
        p = gl ? (void *)GetProcAddress(gl, name) : 0;
    }
    return p;
}

// ---- State ------------------------------------------------------------------

struct PcImage {
    GLuint texture;
    int width;
    int height;
    int pow2_width;   // The SDK's padded size: REPEAT needs width == pow2_width
    int pow2_height;
    int loaded;       // "In GPU memory" as the texture cache decided (pf_image_load)
    unsigned address; // Its GPU address (bookkeeping: the PC has no VRAM limit)
};

// One GPU-ready vertex: pixel position, depth 0..1, w = 1/q, texel
// coordinates, 0..255 color, mode bits (shade | addressing << 4 | keyed << 8)
// and key.
struct PcVertex {
    float x, y, depth, w;
    float u, v;
    float r, g, b;
    unsigned mode, key;
};

#define PC_MAX_BATCH (3 * 16384)

static GLuint pcProgram, pcVao, pcVbo, pcFbo, pcColor, pcDepth;
static GLint pcUniformSize;
static struct PcImage pcImages[PF_MAX_IMAGES];
static int pcImageCount;
static struct PcVertex pcBatch[PC_MAX_BATCH];
static int pcBatchCount;
// Batch state: everything else is per vertex.
static int pcBatchImage = -1;
static unsigned pcBatchFlags;
static unsigned pcFrameQueued, pcFrameRejected;

static void pc_flush(void);

// ---- Setup ------------------------------------------------------------------

static const char *pcVertexShader =
    "#version 330 core\n"
    "layout(location = 0) in vec4 a_pos;\n"     // pixels x, y; depth 0..1; w = 1/q
    "layout(location = 1) in vec2 a_uv;\n"
    "layout(location = 2) in vec3 a_rgb;\n"
    "layout(location = 3) in uvec2 a_mode;\n"
    "out vec2 v_uv;\n"
    "noperspective out vec3 v_rgb;\n"
    "flat out uvec2 v_mode;\n"
    "void main() {\n"
    "    float w = a_pos.w;\n"
    "    vec2 ndc = vec2(a_pos.x / 320.0 - 1.0, 1.0 - a_pos.y / 240.0);\n"
    "    gl_Position = vec4(ndc * w, (a_pos.z * 2.0 - 1.0) * w, w);\n"
    "    v_uv = a_uv;\n"
    "    v_rgb = a_rgb;\n"
    "    v_mode = a_mode;\n"
    "}\n";

// Colors follow the Nano GPU reference: RGB565 expands by bit replication,
// modulation is (t * c + 127) / 255, and the framebuffer stores RGB565.
static const char *pcFragmentShader =
    "#version 330 core\n"
    "uniform usampler2D u_tex;\n"
    "uniform ivec2 u_size;\n"
    "in vec2 v_uv;\n"
    "noperspective in vec3 v_rgb;\n"
    "flat in uvec2 v_mode;\n"
    "out vec4 o_color;\n"
    "uvec3 expand565(uint c) {\n"
    "    uint r = (c >> 11) & 31u, g = (c >> 5) & 63u, b = c & 31u;\n"
    "    return uvec3((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2));\n"
    "}\n"
    "int address(int t, int size, bool repeat) {\n"
    "    return repeat ? (t & (size - 1)) : clamp(t, 0, size - 1);\n"
    "}\n"
    "void main() {\n"
    "    uint shade = v_mode.x & 7u;\n"
    "    uvec3 color = uvec3(clamp(floor(v_rgb + 0.5), 0.0, 255.0));\n"
    "    if (shade >= 2u) {\n"
    "        ivec2 t = ivec2(floor(v_uv));\n"
    "        t.x = address(t.x, u_size.x, (v_mode.x & 16u) != 0u);\n"
    "        t.y = address(t.y, u_size.y, (v_mode.x & 32u) != 0u);\n"
    "        uint texel = texelFetch(u_tex, t, 0).r;\n"
    "        if ((v_mode.x & 256u) != 0u && texel == v_mode.y) discard;\n"
    "        uvec3 tc = expand565(texel);\n"
    "        color = shade == 2u ? tc : (tc * color + 127u) / 255u;\n"
    "    }\n"
    "    uint stored = ((color.r >> 3) << 11) | ((color.g >> 2) << 5) | (color.b >> 3);\n"
    "    o_color = vec4(vec3(expand565(stored)) / 255.0, 1.0);\n"
    "}\n";

static GLuint pc_compile(GLenum type, const char *source) {
    GLuint shader = glCreateShader_(type);
    glShaderSource_(shader, 1, &source, 0);
    glCompileShader_(shader);
    GLint ok = 0;
    glGetShaderiv_(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog_(shader, sizeof log, 0, log);
        fprintf(stderr, "MPC3D: shader compile failed:\n%s\n", log);
        return 0;
    }
    return shader;
}

int pcr_init(void) {
    const char *missing = 0;
#define PC_GL_LOAD(ret, name, args) if (!(name##_ = (PFN_##name)pcr_gl_proc(#name))) missing = #name;
    PC_GL_LIST(PC_GL_LOAD)
    if (missing) {
        fprintf(stderr, "MPC3D: OpenGL 3.3 function %s is unavailable\n", missing);
        return 0;
    }
    GLuint vs = pc_compile(GL_VERTEX_SHADER, pcVertexShader);
    GLuint fs = pc_compile(GL_FRAGMENT_SHADER, pcFragmentShader);
    if (!vs || !fs) return 0;
    pcProgram = glCreateProgram_();
    glAttachShader_(pcProgram, vs);
    glAttachShader_(pcProgram, fs);
    glLinkProgram_(pcProgram);
    GLint ok = 0;
    glGetProgramiv_(pcProgram, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog_(pcProgram, sizeof log, 0, log);
        fprintf(stderr, "MPC3D: shader link failed:\n%s\n", log);
        return 0;
    }
    glUseProgram_(pcProgram);
    glUniform1i_(glGetUniformLocation_(pcProgram, "u_tex"), 0);
    pcUniformSize = glGetUniformLocation_(pcProgram, "u_size");

    glGenVertexArrays_(1, &pcVao);
    glBindVertexArray_(pcVao);
    glGenBuffers_(1, &pcVbo);
    glBindBuffer_(GL_ARRAY_BUFFER, pcVbo);
    GLsizei stride = (GLsizei)sizeof(struct PcVertex);
    glVertexAttribPointer_(0, 4, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(struct PcVertex, x));
    glVertexAttribPointer_(1, 2, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(struct PcVertex, u));
    glVertexAttribPointer_(2, 3, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(struct PcVertex, r));
    glVertexAttribIPointer_(3, 2, GL_UNSIGNED_INT, stride, (const void *)offsetof(struct PcVertex, mode));
    for (GLuint i = 0; i < 4; ++i) glEnableVertexAttribArray_(i);
    glBindVertexArray_(0);

    // The 640x480 render target: color and D24 depth.
    glGenTextures(1, &pcColor);
    glBindTexture(GL_TEXTURE_2D, pcColor);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8_, PF_WIDTH, PF_HEIGHT, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenRenderbuffers_(1, &pcDepth);
    glBindRenderbuffer_(GL_RENDERBUFFER, pcDepth);
    glRenderbufferStorage_(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, PF_WIDTH, PF_HEIGHT);
    glGenFramebuffers_(1, &pcFbo);
    glBindFramebuffer_(GL_FRAMEBUFFER, pcFbo);
    glFramebufferTexture2D_(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, pcColor, 0);
    glFramebufferRenderbuffer_(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, pcDepth);
    int complete = glCheckFramebufferStatus_(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer_(GL_FRAMEBUFFER, 0);
    if (!complete) {
        fprintf(stderr, "MPC3D: render target incomplete\n");
        return 0;
    }
    return 1;
}

unsigned pcr_color_texture(void) { return pcColor; }
unsigned pcr_framebuffer(void) { return pcFbo; }
unsigned pcr_queued(void) { return pcFrameQueued; }
unsigned pcr_rejected(void) { return pcFrameRejected; }

void pcr_read_rgba(unsigned char *rgba) {
    glBindFramebuffer_(GL_READ_FRAMEBUFFER, pcFbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, PF_WIDTH, PF_HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindFramebuffer_(GL_READ_FRAMEBUFFER, 0);
}

void pcr_blit_to(unsigned fbo, int x, int y, int width, int height) {
    glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, fbo);
    glBindFramebuffer_(GL_READ_FRAMEBUFFER, pcFbo);
    glBlitFramebuffer_(0, 0, PF_WIDTH, PF_HEIGHT, x, y, x + width, y + height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer_(GL_READ_FRAMEBUFFER, 0);
}

// ---- Images -----------------------------------------------------------------

static int pc_pow2(int n) {
    int p = 1;
    while (p < n) p <<= 1;
    return p;
}

static void pc_upload(struct PcImage *image, const unsigned short *pixels, int width, int height) {
    image->width = width;
    image->height = height;
    image->pow2_width = pc_pow2(width);
    image->pow2_height = pc_pow2(height);
    glBindTexture(GL_TEXTURE_2D, image->texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R16UI, width, height, 0, GL_RED_INTEGER, GL_UNSIGNED_SHORT, pixels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}

// The OpenGL texture is made at once (the PC has memory to spare); whether
// the image counts as "in GPU memory" follows pf_image_load/unload, as on the
// device, so triangles with an unloaded image are rejected the same way.
int pf_image_register(const unsigned short *pixels, int width, int height) {
    if (!pixels || width < 1 || height < 1 || width > 1024 || height > 1024) return PF_NO_IMAGE;
    if (pcImageCount >= PF_MAX_IMAGES) return PF_NO_IMAGE;
    pc_flush();   // Queued triangles keep their texture; pc_flush rebinds it.
    struct PcImage *image = &pcImages[pcImageCount];
    glGenTextures(1, &image->texture);
    pc_upload(image, pixels, width, height);
    image->loaded = 0;
    image->address = 0;
    return pcImageCount++;
}

unsigned pf_image_bytes(int width, int height) {
    if (width < 1 || height < 1 || width > 1024 || height > 1024) return 0u;
    unsigned tw = (unsigned)pc_pow2(width), th = (unsigned)pc_pow2(height);
    return (tw < 2u ? 4u : tw * 2u) * th;   // The SDK's padded layout
}

int pf_image_load(int image, unsigned address) {
    if (image < 0 || image >= pcImageCount) return 0;
    pcImages[image].loaded = 1;
    pcImages[image].address = address;
    return 1;
}

void pf_image_unload(int image) {
    if (image >= 0 && image < pcImageCount) pcImages[image].loaded = 0;
}

void pf_gpu_wait(void) { pc_flush(); }

int pf_image_update(int handle, const unsigned short *pixels, int width, int height) {
    if (handle < 0 || handle >= pcImageCount || !pixels || width < 1 || height < 1 ||
        width > 1024 || height > 1024) return 0;
    pc_flush();
    pc_upload(&pcImages[handle], pixels, width, height);
    return 1;
}

int pcr_image_update(int handle, const unsigned short *pixels, int width, int height) {
    return pf_image_update(handle, pixels, width, height);
}

void pcr_images_reset(void) {
    pc_flush();
    for (int i = 0; i < pcImageCount; ++i) glDeleteTextures(1, &pcImages[i].texture);
    pcImageCount = 0;
    pcBatchImage = -1;
}

// ---- Drawing ----------------------------------------------------------------

static void pc_gpu_reset(void);

static void pc_flush(void) {
    if (!pcBatchCount) return;
    if (pcBatchFlags & PF_DEPTH_TEST) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
    } else if (pcBatchFlags & PF_DEPTH_WRITE) {
        glEnable(GL_DEPTH_TEST);          // GL writes depth only with the test on
        glDepthFunc(GL_ALWAYS);
    } else {
        glDisable(GL_DEPTH_TEST);
    }
    glDepthMask((pcBatchFlags & PF_DEPTH_WRITE) ? GL_TRUE : GL_FALSE);
    GLboolean color = (pcBatchFlags & PF_COLOR_WRITE) ? GL_TRUE : GL_FALSE;
    glColorMask(color, color, color, color);
    if (pcBatchImage >= 0) {
        glActiveTexture_(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, pcImages[pcBatchImage].texture);
        glUniform2i_(pcUniformSize, pcImages[pcBatchImage].width, pcImages[pcBatchImage].height);
    }
    glBindBuffer_(GL_ARRAY_BUFFER, pcVbo);
    glBufferData_(GL_ARRAY_BUFFER, (GLsizeiptr)(pcBatchCount * sizeof(struct PcVertex)), pcBatch, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, pcBatchCount);
    pcBatchCount = 0;
}

static void pc_batch_state(int image, unsigned flags) {
    unsigned state = flags & (PF_COLOR_WRITE | PF_DEPTH_TEST | PF_DEPTH_WRITE);
    if (pcBatchCount && ((image >= 0 && image != pcBatchImage) || state != pcBatchFlags)) pc_flush();
    if (image >= 0) pcBatchImage = image;
    pcBatchFlags = state;
    if (pcBatchCount + 6 > PC_MAX_BATCH) pc_flush();
}

void pcr_begin(unsigned rgb) {
    pcBatchCount = 0;
    pcFrameQueued = 0;
    pcFrameRejected = 0;
    pc_gpu_reset();
    // Other GL users (the editor's UI) may have changed any state.
    glBindFramebuffer_(GL_FRAMEBUFFER, pcFbo);
    glViewport(0, 0, PF_WIDTH, PF_HEIGHT);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glUseProgram_(pcProgram);
    glBindVertexArray_(pcVao);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    // The clear color as the RGB565 framebuffer stores it.
    unsigned r5 = (rgb & 0xffu) >> 3, g6 = ((rgb >> 8) & 0xffu) >> 2, b5 = ((rgb >> 16) & 0xffu) >> 3;
    glClearColor((float)((r5 << 3) | (r5 >> 2)) / 255.0f, (float)((g6 << 2) | (g6 >> 4)) / 255.0f,
                 (float)((b5 << 3) | (b5 >> 2)) / 255.0f, 1.0f);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void pcr_end(void) {
    pc_flush();
    glBindVertexArray_(0);
    glUseProgram_(0);
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_DEPTH_TEST);
    glBindFramebuffer_(GL_FRAMEBUFFER, 0);
}

// A vertex during screen clipping (the SDK's GdTriVertex).
struct PcTri {
    float x, y;
    int ix, iy;
    long long z16;   // Q16 D24 depth
    float r, g, b;
    float q, uq, vq;
};

static int pc_round_even(float value) {
    int integer = (int)value;
    float remainder = value - (float)integer;
    if (remainder > 0.5f || (remainder == 0.5f && (integer & 1))) ++integer;
    if (remainder < -0.5f || (remainder == -0.5f && (integer & 1))) --integer;
    return integer;
}

static long long pc_q16(float value) {
    int integer = (int)value;
    return (long long)integer * 65536 + pc_round_even((value - (float)integer) * 65536.0f);
}

static float pc_floorf(float value) {
    if (!(value > -1073741824.0f && value < 1073741824.0f)) return value;
    float t = (float)(int)value;
    return t > value ? t - 1.0f : t;
}

static float pc_repeat_shift(float a, float b, float c, float period) {
    float low = a, high = a;
    if (b < low) low = b;
    if (c < low) low = c;
    if (b > high) high = b;
    if (c > high) high = c;
    return pc_floorf((low + high) * 0.5f / period) * period;
}

static void pc_tri_load(struct PcTri *out, const struct PfVertex *in, int sample) {
    out->ix = in->x; out->iy = in->y;
    out->x = (float)in->x; out->y = (float)in->y;
    out->z16 = (long long)in->z * 256;
    out->r = (float)(in->rgb & 255u);
    out->g = (float)((in->rgb >> 8) & 255u);
    out->b = (float)((in->rgb >> 16) & 255u);
    out->q = sample ? in->q : 1.0f;
    out->uq = sample ? in->u * in->q : 0.0f;
    out->vq = sample ? in->v * in->q : 0.0f;
}

static float pc_tri_distance(const struct PcTri *v, int plane) {
    if (plane == 0) return v->x;
    if (plane == 1) return 10240.0f - v->x;
    if (plane == 2) return v->y;
    return 7680.0f - v->y;
}

// gd_tri_clip: clip to one screen edge in Q4.
static int pc_tri_clip(const struct PcTri *in, int count, struct PcTri *out, int plane) {
    int used = 0;
    const struct PcTri *prev = &in[count - 1];
    float before = pc_tri_distance(prev, plane);
    for (int i = 0; i < count; ++i) {
        const struct PcTri *next = &in[i];
        float after = pc_tri_distance(next, plane);
        if ((before < 0.0f && after > 0.0f) || (before > 0.0f && after < 0.0f)) {
            const struct PcTri *a = prev, *b = next;
            float t = before / (before - after);
            if (before < 0.0f) {
                a = next; b = prev;
                t = after / (after - before);
            }
            struct PcTri *v = &out[used++];
            v->x = a->x + (b->x - a->x) * t;
            v->y = a->y + (b->y - a->y) * t;
            if (plane == 0) v->x = 0.0f;
            if (plane == 1) v->x = 10240.0f;
            if (plane == 2) v->y = 0.0f;
            if (plane == 3) v->y = 7680.0f;
            v->ix = pc_round_even(v->x);
            v->iy = pc_round_even(v->y);
            v->z16 = a->z16 + pc_q16((float)(b->z16 - a->z16) * (1.0f / 65536.0f) * t);
            v->r = a->r + (b->r - a->r) * t;
            v->g = a->g + (b->g - a->g) * t;
            v->b = a->b + (b->b - a->b) * t;
            v->q = a->q + (b->q - a->q) * t;
            v->uq = a->uq + (b->uq - a->uq) * t;
            v->vq = a->vq + (b->vq - a->vq) * t;
        }
        if (after >= 0.0f) out[used++] = *next;
        prev = next;
        before = after;
    }
    return used;
}

static void pc_put(const struct PcTri *p, float u, float v, float w, unsigned mode, unsigned key) {
    struct PcVertex *o = &pcBatch[pcBatchCount++];
    o->x = (float)p->ix / 16.0f;
    o->y = (float)p->iy / 16.0f;
    o->depth = (float)((double)p->z16 / (65536.0 * 16777216.0));
    o->w = w;
    o->u = u; o->v = v;
    o->r = p->r; o->g = p->g; o->b = p->b;
    o->mode = mode; o->key = key;
}

// ---- Nano GPU cost estimate -------------------------------------------------
// Arithmetic over the documented executor timings (Nano-20K-GPU
// GPU_ARCHITECTURE.md sections 5, 6 and 8), not a model of its output: a PC
// preview number for how long the device GPU spends on a frame. The frame's
// records are replayed in the GPU's order (tile by tile, records in list
// order, window rows left to right). Per tile a record is binned to (the SDK's
// exact tile test): the record fetch, the GPU's setup of a triangle for the
// tile, and one clock per sample visited until the row exits past the
// triangle's right edges. Textured samples go through the documented texture
// cache (direct mapped, 64 lines of 16 RGB565 texels); each miss stalls the
// rasterizer for a line refill. Per drawn tile: attachment load/store. The
// GPU core runs at 58.5 MHz.
#define PC_GPU_HZ 58500000.0
#define PC_GPU_RECORD_CLOCKS 30u    // Reference and record fetch, 3..25 words
#define PC_GPU_SETUP_CLOCKS 77u     // Average setup of a triangle in one tile
#define PC_GPU_TILE_CLOCKS 1600u    // Color load/store, depth store or discard
#define PC_GPU_MISS_CLOCKS 30u      // One 16-texel line refill through shared SDRAM
#define PC_GPU_MAX_RECORDS 8192

struct PcGpuRecord {
    int x[3], y[3];               // Q4, positive area
    float q[3], u[3], v[3];       // Normalized weights and texel coordinates
    int left, top, right, bottom; // Pixel-center bounds
    int rect;                     // A rectangle, mask or sprite record: covers its bounds
    int sprite;                   // A sprite: texel (sx, sy) at (left, top), 1:1
    int sx, sy;
    int image;                    // Sampled texture, or -1
    unsigned addressing;
};
static struct PcGpuRecord pcGpuRec[PC_GPU_MAX_RECORDS];
static int pcGpuRecCount;
static int pcGpuDone;
static double pcGpuMs;
static unsigned pcGpuRefs, pcGpuTiles, pcGpuExact;
static unsigned long long pcGpuSamples, pcGpuCovered, pcGpuTexels, pcGpuMisses;

static void pc_gpu_record(int x0, int y0, int x1, int y1, int x2, int y2, const float *q,
                          const float *u, const float *v, int left, int top, int right, int bottom,
                          int image, unsigned addressing) {
    if (pcGpuRecCount >= PC_GPU_MAX_RECORDS) return;
    struct PcGpuRecord *r = &pcGpuRec[pcGpuRecCount++];
    long long area = (long long)(x1 - x0) * (y2 - y0) - (long long)(y1 - y0) * (x2 - x0);
    int i1 = area < 0 ? 2 : 1, i2 = area < 0 ? 1 : 2;   // gd_tri_emit's orientation
    int xs[3] = { x0, x1, x2 }, ys[3] = { y0, y1, y2 };
    int order[3] = { 0, i1, i2 };
    for (int k = 0; k < 3; ++k) {
        r->x[k] = xs[order[k]]; r->y[k] = ys[order[k]];
        r->q[k] = q ? q[order[k]] : 1.0f;
        r->u[k] = u ? u[order[k]] : 0.0f;
        r->v[k] = v ? v[order[k]] : 0.0f;
    }
    r->left = left; r->top = top; r->right = right; r->bottom = bottom;
    r->image = image; r->addressing = addressing;
    r->rect = 0;
    r->sprite = 0;
    pcGpuDone = 0;
}

// A rectangle record (pf_rect, or a pf_mask glyph): no planes, no edges.
static void pc_gpu_rect(int left, int top, int right, int bottom) {
    if (pcGpuRecCount >= PC_GPU_MAX_RECORDS || left >= right || top >= bottom) return;
    struct PcGpuRecord *r = &pcGpuRec[pcGpuRecCount++];
    memset(r, 0, sizeof *r);
    r->left = left; r->top = top; r->right = right; r->bottom = bottom;
    r->image = -1;
    r->rect = 1;
    pcGpuDone = 0;
}

// A sprite record (pf_sprite): a rectangle sampling its texture 1:1.
static void pc_gpu_sprite(int left, int top, int right, int bottom, int image, int sx, int sy) {
    if (pcGpuRecCount >= PC_GPU_MAX_RECORDS || left >= right || top >= bottom) return;
    struct PcGpuRecord *r = &pcGpuRec[pcGpuRecCount++];
    memset(r, 0, sizeof *r);
    r->left = left; r->top = top; r->right = right; r->bottom = bottom;
    r->image = image;
    r->rect = 1;
    r->sprite = 1;
    r->sx = sx; r->sy = sy;
    pcGpuDone = 0;
}

// gd_plane_fast's sliver test: such planes take the SDK's exact setup, three
// 64-bit divisions (firmware numeric service calls on the RP2350).
static void pc_count_plane(long long a, long long b, long long c, int dx1, int dy1, int dx2, int dy2, int area) {
    long long nx = (b - a) * dy2 - (c - a) * dy1;
    long long ny = (c - a) * dx1 - (b - a) * dx2;
    float scale = 1.0f / ((float)area * 65536.0f);
    float stepX = (float)nx * scale * 16.0f, stepY = (float)ny * scale * 16.0f;
    int ex = max(abs(dx1), abs(dx2)), ey = max(abs(dy1), abs(dy2));
    float growth = (fabsf(stepX) * (float)ex + fabsf(stepY) * (float)ey) * 0.0625f;
    float span = fmaxf(fabsf((float)(b - a)), fabsf((float)(c - a))) * (1.0f / 65536.0f);
    if (growth > span * 8.0f + 1048576.0f) ++pcGpuExact;
}

static int pc_texel(float t, int size, int repeat) {
    int i = (int)floorf(t);
    if (repeat) return i & (size - 1);
    return i < 0 ? 0 : (i >= size ? size - 1 : i);
}

static void pc_gpu_evaluate(void) {
    if (pcGpuDone) return;
    pcGpuDone = 1;
    unsigned long long clocks = 0;
    unsigned cacheTag[64];
    for (int i = 0; i < 64; ++i) cacheTag[i] = 0xffffffffu;
    // The GPU empties its texture cache when a record binds a different
    // texture than the previous textured record (and at the pass start).
    int boundImage = -1;
    pcGpuRefs = 0; pcGpuTiles = 0;
    pcGpuSamples = 0; pcGpuCovered = 0; pcGpuTexels = 0; pcGpuMisses = 0;
    for (int ty = 0; ty < PF_HEIGHT / 32; ++ty) {
        for (int tx = 0; tx < PF_WIDTH / 32; ++tx) {
            int used = 0;
            for (int ri = 0; ri < pcGpuRecCount; ++ri) {
                const struct PcGpuRecord *r = &pcGpuRec[ri];
                int wx0 = max(r->left, tx * 32), wx1 = min(r->right - 1, tx * 32 + 31);
                int wy0 = max(r->top, ty * 32), wy1 = min(r->bottom - 1, ty * 32 + 31);
                if (wx0 > wx1 || wy0 > wy1) continue;
                if (r->rect) {
                    unsigned n = (unsigned)((wx1 - wx0 + 1) * (wy1 - wy0 + 1));
                    used = 1;
                    ++pcGpuRefs;
                    clocks += PC_GPU_RECORD_CLOCKS + n;
                    pcGpuSamples += n;
                    pcGpuCovered += n;
                    if (r->sprite && r->image >= 0) {
                        const struct PcImage *tex = &pcImages[r->image];
                        if (r->image != boundImage) {
                            for (int i = 0; i < 64; ++i) cacheTag[i] = 0xffffffffu;
                            boundImage = r->image;
                        }
                        for (int y = wy0; y <= wy1; ++y)
                            for (int x = wx0; x <= wx1; ++x) {
                                int iu = r->sx + x - r->left, iv = r->sy + y - r->top;
                                unsigned line = (tex->address + (unsigned)(iv * tex->pow2_width + iu) * 2u) >> 5;
                                ++pcGpuTexels;
                                if (cacheTag[line & 63u] != line) {
                                    cacheTag[line & 63u] = line;
                                    ++pcGpuMisses;
                                    clocks += PC_GPU_MISS_CLOCKS;
                                }
                            }
                    }
                    continue;
                }
                long long A[3], B[3], C[3];
                for (int e = 0; e < 3; ++e) {
                    int n = (e + 1) % 3;
                    long long dx = r->x[n] - r->x[e], dy = r->y[n] - r->y[e];
                    A[e] = -dy; B[e] = dx; C[e] = dy * r->x[e] - dx * r->y[e];
                }
                // The SDK's exact tile test: each edge's best corner of the window.
                int keep = 1;
                for (int e = 0; e < 3 && keep; ++e) {
                    long long cx = (long long)(A[e] > 0 ? wx1 : wx0) * 16 + 8;
                    long long cy = (long long)(B[e] > 0 ? wy1 : wy0) * 16 + 8;
                    if (A[e] * cx + B[e] * cy + C[e] < 0) keep = 0;
                }
                if (!keep) continue;
                used = 1;
                ++pcGpuRefs;
                clocks += PC_GPU_RECORD_CLOCKS + PC_GPU_SETUP_CLOCKS;
                const struct PcImage *tex = r->image >= 0 ? &pcImages[r->image] : NULL;
                if (tex && r->image != boundImage) {
                    for (int i = 0; i < 64; ++i) cacheTag[i] = 0xffffffffu;
                    boundImage = r->image;
                }
                double area = (double)(A[1] * r->x[0] + B[1] * r->y[0] + C[1]);
                for (int y = wy0; y <= wy1; ++y) {
                    long long sy = (long long)y * 16 + 8;
                    for (int x = wx0; x <= wx1; ++x) {
                        long long sx = (long long)x * 16 + 8;
                        long long e0 = A[0] * sx + B[0] * sy + C[0];
                        long long e1 = A[1] * sx + B[1] * sy + C[1];
                        long long e2 = A[2] * sx + B[2] * sy + C[2];
                        ++clocks;
                        ++pcGpuSamples;
                        if (e0 >= 0 && e1 >= 0 && e2 >= 0) {
                            ++pcGpuCovered;
                            if (tex && area > 0.0) {
                                // Barycentric weights: edge e is opposite vertex (e + 2) % 3.
                                double l0 = (double)e1 / area, l1 = (double)e2 / area, l2 = (double)e0 / area;
                                double qq = l0 * r->q[0] + l1 * r->q[1] + l2 * r->q[2];
                                double uu = (l0 * r->q[0] * r->u[0] + l1 * r->q[1] * r->u[1] + l2 * r->q[2] * r->u[2]) / qq;
                                double vv = (l0 * r->q[0] * r->v[0] + l1 * r->q[1] * r->v[1] + l2 * r->q[2] * r->v[2]) / qq;
                                int iu = pc_texel((float)uu, tex->pow2_width, (r->addressing & PF_U_REPEAT) != 0);
                                int iv = pc_texel((float)vv, tex->pow2_height, (r->addressing & PF_V_REPEAT) != 0);
                                unsigned addr = tex->address + (unsigned)(iv * tex->pow2_width + iu) * 2u;
                                unsigned line = addr >> 5;
                                ++pcGpuTexels;
                                if (cacheTag[line & 63u] != line) {
                                    cacheTag[line & 63u] = line;
                                    ++pcGpuMisses;
                                    clocks += PC_GPU_MISS_CLOCKS;
                                }
                            }
                        }
                        // Row exit: a failed edge that cannot improve to the right.
                        if ((A[0] <= 0 && e0 < 0) || (A[1] <= 0 && e1 < 0) || (A[2] <= 0 && e2 < 0)) break;
                    }
                }
            }
            if (used) {
                ++pcGpuTiles;
                clocks += PC_GPU_TILE_CLOCKS;
            }
        }
    }
    pcGpuMs = (double)clocks * 1000.0 / PC_GPU_HZ;
}

// Estimated device GPU time of the frame (after it ends), its records, tile references
// and planes the SDK must set up exactly.
double pcr_gpu_ms(void) { pc_gpu_evaluate(); return pcGpuMs; }
unsigned pcr_gpu_records(void) { return (unsigned)pcGpuRecCount; }
unsigned pcr_gpu_refs(void) { pc_gpu_evaluate(); return pcGpuRefs; }
unsigned pcr_gpu_exact(void) { return pcGpuExact; }
void pcr_gpu_breakdown(void) {
    pc_gpu_evaluate();
    printf("GPU estimate: %.1f ms; tiles %u, tile references %u, samples walked %llu, "
           "covered %llu, texels %llu, texture cache misses %llu\n",
           pcGpuMs, pcGpuTiles, pcGpuRefs, pcGpuSamples, pcGpuCovered, pcGpuTexels, pcGpuMisses);
}

static void pc_gpu_reset(void) {
    pcGpuRecCount = 0;
    pcGpuExact = 0;
    pcGpuDone = 0;
}

// gd_tri_emit's acceptance rules, then the triangle goes to the batch.
static int pc_tri_emit(const struct PcTri *p0, const struct PcTri *p1, const struct PcTri *p2,
                       unsigned flags, unsigned shade, unsigned rgb, int image, unsigned addressing,
                       unsigned key, int sample) {
    int area = (p1->ix - p0->ix) * (p2->iy - p0->iy) - (p1->iy - p0->iy) * (p2->ix - p0->ix);
    if (!area) return 0;
    int x0 = p0->ix, y0 = p0->iy, x1 = p1->ix, y1 = p1->iy, x2 = p2->ix, y2 = p2->iy;
    int minx = min(x0, min(x1, x2)), miny = min(y0, min(y1, y2));
    int maxx = max(x0, max(x1, x2)), maxy = max(y0, max(y1, y2));
    int left = max(0, (minx + 7) / 16), top = max(0, (miny + 7) / 16);
    int right = min(PF_WIDTH, (maxx + 8) / 16), bottom = min(PF_HEIGHT, (maxy + 8) / 16);
    if (left >= right || top >= bottom) return 0;
    float u[3] = { 0.0f, 0.0f, 0.0f }, v[3] = { 0.0f, 0.0f, 0.0f }, w[3] = { 1.0f, 1.0f, 1.0f };
    float qn[3] = { 0.0f, 0.0f, 0.0f };
    if (sample) {
        const struct PcImage *tex = &pcImages[image];
        float peak = p0->q;
        if (p1->q > peak) peak = p1->q;
        if (p2->q > peak) peak = p2->q;
        float k = 0.5f / peak;
        float q0 = p0->q * k, q1 = p1->q * k, q2 = p2->q * k;
        if (!(q0 >= 0.0078125f && q1 >= 0.0078125f && q2 >= 0.0078125f)) return 0;
        qn[0] = q0; qn[1] = q1; qn[2] = q2;
        u[0] = p0->uq / p0->q; u[1] = p1->uq / p1->q; u[2] = p2->uq / p2->q;
        v[0] = p0->vq / p0->q; v[1] = p1->vq / p1->q; v[2] = p2->vq / p2->q;
        if (addressing & PF_U_REPEAT) {
            float shift = pc_repeat_shift(u[0], u[1], u[2], (float)tex->pow2_width);
            u[0] -= shift; u[1] -= shift; u[2] -= shift;
        }
        if (addressing & PF_V_REPEAT) {
            float shift = pc_repeat_shift(v[0], v[1], v[2], (float)tex->pow2_height);
            v[0] -= shift; v[1] -= shift; v[2] -= shift;
        }
        for (int i = 0; i < 3; ++i)
            if (!(fabsf(u[i]) <= 1024.0f && fabsf(v[i]) <= 1024.0f)) return 0;
        w[0] = 1.0f / p0->q; w[1] = 1.0f / p1->q; w[2] = 1.0f / p2->q;
    }
    unsigned mode = shade | (sample ? addressing << 4 : 0u) | ((flags & PF_COLOR_KEY) ? 256u : 0u);
    pc_batch_state(sample ? image : -1, flags);
    // Flat shades carry their color in every vertex.
    int flat = shade == PF_SHADE_FLAT || shade == PF_SHADE_TEXTURE_FLAT;
    struct PcTri t[3];
    t[0] = *p0; t[1] = *p1; t[2] = *p2;
    for (int i = 0; i < 3; ++i) {
        if (flat) {
            t[i].r = (float)(rgb & 255u);
            t[i].g = (float)((rgb >> 8) & 255u);
            t[i].b = (float)((rgb >> 16) & 255u);
        }
        pc_put(&t[i], u[i], v[i], w[i], mode, key & 0xffffu);
    }
    {
        int dx1 = x1 - x0, dy1 = y1 - y0, dx2 = x2 - x0, dy2 = y2 - y0, ar = abs(area);
        if (flags & (PF_DEPTH_TEST | PF_DEPTH_WRITE)) pc_count_plane(p0->z16, p1->z16, p2->z16, dx1, dy1, dx2, dy2, ar);
        if (sample) {
            pc_count_plane(pc_q16(qn[0] * 2097152.0f), pc_q16(qn[1] * 2097152.0f), pc_q16(qn[2] * 2097152.0f), dx1, dy1, dx2, dy2, ar);
            pc_count_plane(pc_q16(u[0] * qn[0] * 2048.0f), pc_q16(u[1] * qn[1] * 2048.0f), pc_q16(u[2] * qn[2] * 2048.0f), dx1, dy1, dx2, dy2, ar);
            pc_count_plane(pc_q16(v[0] * qn[0] * 2048.0f), pc_q16(v[1] * qn[1] * 2048.0f), pc_q16(v[2] * qn[2] * 2048.0f), dx1, dy1, dx2, dy2, ar);
        }
    }
    pc_gpu_record(x0, y0, x1, y1, x2, y2, sample ? qn : NULL, u, v, left, top, right, bottom,
                  sample ? image : -1, addressing);
    return 1;
}

int pf_triangle(const struct PfVertex *a, const struct PfVertex *b, const struct PfVertex *c,
                uint flags, uint shade, uint rgb, int image, uint addressing, uint key) {
    int queued = 0;
    // gpu_draw_triangle_ex's checks, in its order.
    if (shade > PF_SHADE_TEXTURE_GOURAUD || (flags & ~(PF_COLOR_WRITE | PF_DEPTH_TEST | PF_DEPTH_WRITE | PF_COLOR_KEY | PF_CULL)) || (addressing & ~3u)) goto done;
    int textured = shade >= PF_SHADE_TEXTURE;
    if ((flags & PF_COLOR_KEY) && !textured) goto done;
    int sample = textured && (flags & (PF_COLOR_WRITE | PF_COLOR_KEY)) != 0;
    if (abs(a->x) > 1048576 || abs(a->y) > 1048576 || abs(b->x) > 1048576 ||
        abs(b->y) > 1048576 || abs(c->x) > 1048576 || abs(c->y) > 1048576) goto done;
    long long area = (long long)(b->x - a->x) * (c->y - a->y) - (long long)(b->y - a->y) * (c->x - a->x);
    if (!area || (area < 0 && (flags & PF_CULL))) goto done;
    flags &= ~PF_CULL;
    if (sample) {
        // The SDK rejects an image that is not in GPU memory (base 0).
        if (image < 0 || image >= pcImageCount || !pcImages[image].loaded) goto done;
        if (!(a->q > 0.0f && b->q > 0.0f && c->q > 0.0f)) goto done;
        const struct PcImage *tex = &pcImages[image];
        if ((addressing & PF_U_REPEAT) && tex->width != tex->pow2_width) goto done;
        if ((addressing & PF_V_REPEAT) && tex->height != tex->pow2_height) goto done;
    }
    struct PcTri tri[2][8];
    pc_tri_load(&tri[0][0], a, sample);
    pc_tri_load(&tri[0][1], b, sample);
    pc_tri_load(&tri[0][2], c, sample);
    if (shade == PF_SHADE_FLAT && a->x >= 0 && a->y >= 0 && b->x >= 0 && b->y >= 0 &&
        c->x >= 0 && c->y >= 0 && a->x <= 16383 && b->x <= 16383 && c->x <= 16383 &&
        a->y <= 8191 && b->y <= 8191 && c->y <= 8191) {
        // A GPU-setup vertex triangle: drawn within its bounds and the screen.
        pc_batch_state(-1, flags);
        for (int i = 0; i < 3; ++i) {
            tri[0][i].r = (float)(rgb & 255u);
            tri[0][i].g = (float)((rgb >> 8) & 255u);
            tri[0][i].b = (float)((rgb >> 16) & 255u);
            pc_put(&tri[0][i], 0.0f, 0.0f, 1.0f, PF_SHADE_FLAT, 0u);
        }
        {
            int minx = min(a->x, min(b->x, c->x)), miny = min(a->y, min(b->y, c->y));
            int maxx = max(a->x, max(b->x, c->x)), maxy = max(a->y, max(b->y, c->y));
            int l = max(0, (minx + 7) / 16), t = max(0, (miny + 7) / 16);
            int r = min(PF_WIDTH, (maxx + 8) / 16), btm = min(PF_HEIGHT, (maxy + 8) / 16);
            if (l < r && t < btm) pc_gpu_record(a->x, a->y, b->x, b->y, c->x, c->y, NULL, NULL, NULL, l, t, r, btm, -1, 0u);
        }
        queued = 1;
        goto done;
    }
    int inside = 1;
    for (int i = 0; i < 3; ++i)
        if (!(tri[0][i].ix >= 0 && tri[0][i].ix <= 10240 && tri[0][i].iy >= 0 && tri[0][i].iy <= 7680)) inside = 0;
    if (inside) {
        queued = pc_tri_emit(&tri[0][0], &tri[0][1], &tri[0][2], flags, shade, rgb, image, addressing, key, sample);
        goto done;
    }
    int count = 3, src = 0;
    for (int plane = 0; plane < 4 && count >= 3; ++plane) {
        count = pc_tri_clip(tri[src], count, tri[src ^ 1], plane);
        src ^= 1;
    }
    for (int i = 1; i + 1 < count; ++i)
        queued |= pc_tri_emit(&tri[src][0], &tri[src][i], &tri[src][i + 1], flags, shade, rgb, image,
                              addressing, key, sample);
done:
    if (queued) ++pcFrameQueued; else ++pcFrameRejected;
    return queued;
}

void pf_rect(int x0, int y0, int x1, int y1, uint rgb) {
    int left = max(0, min(x0, x1)), top = max(0, min(y0, y1));
    int right = min(PF_WIDTH - 1, max(x0, x1)) + 1, bottom = min(PF_HEIGHT - 1, max(y0, y1)) + 1;
    if (left >= right || top >= bottom) return;
    pc_batch_state(-1, PF_COLOR_WRITE);
    struct PcTri corner[4];
    memset(corner, 0, sizeof corner);
    corner[0].ix = left * 16;  corner[0].iy = top * 16;
    corner[1].ix = right * 16; corner[1].iy = top * 16;
    corner[2].ix = right * 16; corner[2].iy = bottom * 16;
    corner[3].ix = left * 16;  corner[3].iy = bottom * 16;
    for (int i = 0; i < 4; ++i) {
        corner[i].r = (float)(rgb & 255u);
        corner[i].g = (float)((rgb >> 8) & 255u);
        corner[i].b = (float)((rgb >> 16) & 255u);
    }
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; ++i) pc_put(&corner[order[i]], 0.0f, 0.0f, 1.0f, PF_SHADE_FLAT, 0u);
    pc_gpu_rect(left, top, right, bottom);
}

// gpu_draw_sprite_part: a 1:1 copy of image texels, clipped to the screen.
int pf_sprite(int image, int sx, int sy, int width, int height, int x, int y, uint key) {
    if (image < 0 || image >= pcImageCount || !pcImages[image].loaded) return 0;
    const struct PcImage *tex = &pcImages[image];
    if (sx < 0 || sy < 0 || width <= 0 || height <= 0 || sx > tex->width - width || sy > tex->height - height)
        return 0;
    if (x >= PF_WIDTH || y >= PF_HEIGHT || x <= -width || y <= -height) return 0;
    int left = max(x, 0), top = max(y, 0);
    int right = min(x + width, PF_WIDTH), bottom = min(y + height, PF_HEIGHT);
    unsigned keyed = key != PF_NO_KEY;
    pc_batch_state(image, PF_COLOR_WRITE);
    struct PcTri corner[4];
    memset(corner, 0, sizeof corner);
    corner[0].ix = left * 16;  corner[0].iy = top * 16;
    corner[1].ix = right * 16; corner[1].iy = top * 16;
    corner[2].ix = right * 16; corner[2].iy = bottom * 16;
    corner[3].ix = left * 16;  corner[3].iy = bottom * 16;
    float u0 = (float)(sx + left - x), v0 = (float)(sy + top - y);
    float u1 = u0 + (float)(right - left), v1 = v0 + (float)(bottom - top);
    float cu[4] = { u0, u1, u1, u0 }, cv[4] = { v0, v0, v1, v1 };
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; ++i)
        pc_put(&corner[order[i]], cu[order[i]], cv[order[i]], 1.0f, PF_SHADE_TEXTURE | (keyed ? 256u : 0u),
               keyed ? key & 0xffffu : 0u);
    pc_gpu_sprite(left, top, right, bottom, image, sx + left - x, sy + top - y);
    return 1;
}

// The device's mask: set bits are scale x scale squares, clipped to the screen.
void pf_mask(int x, int y, int width, int height, const uint *mask, int scale, uint rgb) {
    if (width <= 0 || height <= 0 || width * height > 160 || scale < 1) return;
    int left = max(0, x), top = max(0, y);
    int right = min(PF_WIDTH, x + width * scale), bottom = min(PF_HEIGHT, y + height * scale);
    if (left >= right || top >= bottom) return;
    pc_batch_state(-1, PF_COLOR_WRITE);
    struct PcTri corner[4];
    memset(corner, 0, sizeof corner);
    for (int i = 0; i < 4; ++i) {
        corner[i].r = (float)(rgb & 255u);
        corner[i].g = (float)((rgb >> 8) & 255u);
        corner[i].b = (float)((rgb >> 16) & 255u);
    }
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    for (int row = 0; row < height; ++row) {
        for (int col = 0; col < width; ++col) {
            unsigned bit = (unsigned)(row * width + col);
            if (!(mask[bit >> 5] & (0x80000000u >> (bit & 31u)))) continue;
            int x0 = max(left, x + col * scale), x1 = min(right, x + (col + 1) * scale);
            int y0 = max(top, y + row * scale), y1 = min(bottom, y + (row + 1) * scale);
            if (x0 >= x1 || y0 >= y1) continue;
            corner[0].ix = x0 * 16; corner[0].iy = y0 * 16;
            corner[1].ix = x1 * 16; corner[1].iy = y0 * 16;
            corner[2].ix = x1 * 16; corner[2].iy = y1 * 16;
            corner[3].ix = x0 * 16; corner[3].iy = y1 * 16;
            if (pcBatchCount + 6 > PC_MAX_BATCH) pc_flush();
            for (int i = 0; i < 6; ++i) pc_put(&corner[order[i]], 0.0f, 0.0f, 1.0f, PF_SHADE_FLAT, 0u);
        }
    }
    pc_gpu_rect(left, top, right, bottom);   // One record over the glyph's box
}
