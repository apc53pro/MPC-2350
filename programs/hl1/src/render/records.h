// Turns screen polygons into GPU records and submits them as one pass.
#ifndef HL_RECORDS_H
#define HL_RECORDS_H
#include "world.h"

// Graphics memory from 0x280000 to the text font.
enum { VRAM_SURFACES = 0x280000, VRAM_SURFACES_END = 0x528000,      // more than 2.5 MB of lit surfaces
       VRAM_LETTERS = 0x528000, VRAM_LETTERS_END = 0x548000,        // letters in the game's fonts
       VRAM_IMAGES = 0x548000, IMAGES_WIDE = 512, IMAGES_HIGH = 224,       // one sheet of pictures for the display
       VRAM_FIGURES = 0x580000, VRAM_FIGURES_END = 0x680000,        // 1 MB of model textures
       VRAM_FRAMES = 0x680000, FRAME_BYTES = 0x25000 };             // two frames of records and lists
enum { POOL_WORDS = 24 * 1024, MAX_REFS = 12288, SPRITE_WORDS = 6, MAX_SPRITES = 384 };      // sprites: room kept for text
// A record (docs/hardware/compact-records.md of the GPU). Its first word: a color and what follows.
enum { BOX = 1 << 24, PICTURE = 3 << 24, STRIP = 1 << 26, TEXTURED = 1 << 27, KEYED = 1 << 28, COLORED = 1 << 30 };
#define DEEP 0x80000000u
// In the first corner.
enum { COLOR_WRITE = 1 << 14, DEPTH_TEST = 1 << 15, DEPTH_WRITE = 1 << 30 };
#define LEAVE_KEY 0x80000000u
enum { KEY_COLOR = 0xf81f };                                        // texels of this color are not drawn

typedef struct {
    uint32_t base;
    uint16_t width, height, pitch;      // power-of-two sides; pitch in bytes
    uint8_t repeat, keyed;
    float s_scale, t_scale, s0, t0;     // texel = s * s_scale - s0
    float s_max, t_max;                 // without repeat: the last texel's far edge
} GpuTexture;

typedef struct { uint32_t triangles, dropped, refs, bytes; } FrameStats;
extern FrameStats frame_stats;

void rec_begin(uint32_t clear_rgb565);
// A convex polygon. tex NULL: flat color. rgb is 0xBBGGRR. colors: one per corner, or NULL.
// Returns 0 if it did not fit or is out of the GPU's range.
int  rec_polygon(const ScreenVert *v, int count, const GpuTexture *tex, uint32_t rgb, const uint32_t *colors);
// Hidden surfaces. Only for polygons that arrive front to back, like the world's:
//   if (rec_visible(v, count)) { draw it with rec_polygon; rec_covers() if it has no holes; }  rec_all_visible();
int  rec_visible(const ScreenVert *v, int count);   // 0: nearer polygons cover all of it. Else rec_polygon skips hidden tiles
void rec_covers(void);                              // what rec_visible saw last now hides later polygons
void rec_all_visible(void);                         // rec_polygon skips nothing
// One line of text on top of everything drawn before it. Needs text_upload.
void rec_text(int column, int row, const char *text);
// A picture from the sheet, on top like text. Black is left out. It must lie inside the screen.
void rec_image(int x, int y, int width, int height, int sheet_x, int sheet_y);
void rec_sheet(uint32_t base);          // where rec_image finds its sheet, IMAGES_WIDE x 512 at most. For the whole frame
// A letter alone in graphics memory, up to 32 x 32, in rows of rec_letter_side(width) pixels. Black is left out.
void rec_letter(int x, int y, int width, int height, uint32_t address);
static inline int rec_letter_side(int width) { return width <= 8 ? 8 : width <= 16 ? 16 : 32; }
void rec_box(int x, int y, int width, int height, uint32_t rgb);    // one color, 0xBBGGRR, on top
int  rec_in_fast_memory(void);          // 0 if another program holds the on-chip memory
void rec_prepare(void);                 // builds the tile lists; no GPU traffic
// Both negative on failure. Upload anything else the frame needs between the two, first what the frame before does not
// use (plat_upload_during_pass): the GPU takes that and these records while it still draws. An ordinary upload waits for
// the end of that, and so does all that follows it.
int  rec_upload(int target);
int  rec_submit(void);                  // starts the pass
const uint32_t *rec_records(uint32_t *words);       // for tests: this frame's records, one after the other
int  rec_tile_refs(int tile, uint32_t *out, int max);   // the first word of each record in the tile
#endif
