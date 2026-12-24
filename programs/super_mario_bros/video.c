/* Nano GPU presentation. Background strips and sprite variants stay in VRAM.
   A camera move changes source rectangles. Tile changes replace only their
   affected texture block, and palette changes invalidate the affected keys. */

enum {
    WIDTH = 640, HEIGHT = 480, LEFT = 64, RIGHT = 576, BINS_X = 20, BINS = 300,
    MAX_DRAWS = 560, MAX_REFS = 4096, RECORD_WORDS = 6, RECORD_BYTES = 4 * RECORD_WORDS,
    PASS = 0x280000, RECORDS = 0x285000, BACKGROUNDS = 0x300000, SPRITES = 0x400000,
    STRIP_W = 32, STRIP_H = 512, BLOCK_H = 16, KEY = 0xf81f,
    GPU_WRITE = 3, GPU_PASS = 4, GPU_BACK = 0x100, GPU_READY = 0x107, GPU_PRESENT = 0x108
};

_Static_assert(PASS + (8 + 2 * BINS + MAX_REFS) * 4 <= RECORDS, "GPU pass range");
_Static_assert(RECORDS + MAX_DRAWS * RECORD_BYTES <= BACKGROUNDS, "GPU record range");
_Static_assert(BACKGROUNDS + 32 * STRIP_W * STRIP_H * 2 <= SPRITES, "GPU background range");

static const uint32_t nes_palette[64] = {
    0x666666,0x002a88,0x1412a7,0x3b00a4,0x5c007e,0x6e0040,0x6c0600,0x561d00,
    0x333500,0x0b4800,0x005200,0x004f08,0x00404d,0,0,0,
    0xadadad,0x155fd9,0x4240ff,0x7527fe,0xa01acc,0xb71e7b,0xb53120,0x994e00,
    0x6b6d00,0x388700,0x0c9300,0x008f32,0x007c8d,0,0,0,
    0xfffeff,0x64b0ff,0x9290ff,0xc676ff,0xf36aff,0xfe6ecc,0xfe8170,0xea9e22,
    0xbcbe00,0x88d800,0x5ce430,0x45e082,0x48cdde,0x4f4f4f,0,0,
    0xfffeff,0xc0dfff,0xd3d2ff,0xe8c8ff,0xfbc2ff,0xfec4ea,0xfeccc5,0xf7d8a5,
    0xe4e594,0xcfee96,0xbdf4ab,0xb3f3cc,0xb5ebf2,0xb8b8b8,0,0
};

static uint32_t bg_cache[32][30][2], sprite_cache[512][16];
static uint32_t records[MAX_DRAWS][RECORD_WORDS];
static uint8_t record_dirty[MAX_DRAWS];
static uint16_t starts[MAX_DRAWS][4], count[BINS], cursor[BINS];
static uint32_t pass[8 + 2 * BINS + MAX_REFS];
static uint32_t pass_sent[sizeof pass / sizeof *pass];
static uint16_t pixels[STRIP_W * BLOCK_H];
static uint8_t blank_tile[512];
static unsigned draw_count, gpu_token, pass_words_sent, last_pass_words;
static uint32_t video_deadline;
static int scene_dirty;
static int gpu_pending, gpu_fault;

static void video_init(void) {
    for (unsigned tile = 0; tile < 512; ++tile) {
        unsigned nonzero = 0;
        for (unsigned i = 0; i < 16; ++i) nonzero |= chr[tile * 16 + i];
        blank_tile[tile] = nonzero == 0;
    }
}

static void video_invalidate(void) {
    gpu_pending = 0;
    pass_words_sent = last_pass_words = 0;
    scene_dirty = 1;
    for (unsigned i = 0; i < MAX_DRAWS; ++i) record_dirty[i] = 1;
    for (unsigned i = 0; i < 32; ++i)
        for (unsigned y = 0; y < 30; ++y)
            bg_cache[i][y][0] = bg_cache[i][y][1] = 0;
    for (unsigned t = 0; t < 512; ++t)
        for (unsigned v = 0; v < 16; ++v) sprite_cache[t][v] = 0;
}

static int video_can_upload(void) {
    return (int32_t)((uint32_t)service(2, 0, 0) - video_deadline) < 0;
}

static int video_upload(uint32_t addr, const void *data, unsigned size) {
    if (!video_can_upload()) return 0;
    const uint8_t *bytes = data;
    while (size) {
        unsigned chunk = size > 956 ? 956 : size;
        uint32_t args[] = {addr, (uintptr_t)bytes, chunk};
        int result = gpu_call(GPU_WRITE, args, 3);
        if (result) { gpu_fault = result; return 0; }
        addr += chunk;
        bytes += chunk;
        size -= chunk;
    }
    return 1;
}

static uint16_t rgb565(uint32_t rgb) {
    return ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x7e0) | ((rgb >> 3) & 31);
}

static uint32_t tile_key(unsigned tile, unsigned pal) {
    unsigned mask = ppu.mask & 1 ? 0x30 : 0x3f;
    return 0x80000000u | tile | ((ppu.palette[pal+1] & mask) << 9) |
           ((ppu.palette[pal+2] & mask) << 15) | ((ppu.palette[pal+3] & mask) << 21);
}

static void decode_tile(uint16_t *out, unsigned stride, uint32_t key, unsigned flip) {
    if (!key) {
        for (unsigned y = 0; y < 16; ++y) {
            for (unsigned x = 0; x < 16; ++x) out[x] = KEY;
            out += stride;
        }
        return;
    }
    const uint8_t *tile = chr + (key & 511) * 16;
    uint16_t colors[4] = {KEY, rgb565(nes_palette[(key >> 9) & 63]),
        rgb565(nes_palette[(key >> 15) & 63]), rgb565(nes_palette[(key >> 21) & 63])};
    for (unsigned y = 0; y < 8; ++y) {
        unsigned row = flip & 2 ? 7 - y : y;
        for (unsigned x = 0; x < 8; ++x) {
            unsigned bit = flip & 1 ? x : 7 - x;
            unsigned color = ((tile[row] >> bit) & 1) | (((tile[row + 8] >> bit) & 1) << 1);
            uint16_t c = colors[color];
            out[x*2] = out[x*2+1] = out[stride+x*2] = out[stride+x*2+1] = c;
        }
        out += stride * 2;
    }
}

static int gpu_draw(uint32_t texture, unsigned tw, unsigned th, int x, int y,
                    int w, int h, int u, int v, unsigned rgb) {
    if (draw_count >= MAX_DRAWS || x < 0 || y < 0 || x+w > WIDTH || y+h > HEIGHT ||
        w <= 0 || h <= 0) { gpu_fault = -2; return 0; }
    unsigned id = draw_count++;
    uint32_t *r = records[id];
    /* A GPU record (N20K-SYS-0.4): 6 words for a keyed sprite, 3 for a rectangle. Points are in 1/16 pixel. */
    uint32_t from = 16u * x | 16u * y << 16, to = 16u * (x+w) | 16u * (y+h) << 16;
    uint32_t sprite[RECORD_WORDS] = {0x1bffffff, texture / 4 | __builtin_ctz(tw | 1024) << 21 | __builtin_ctz(th | 1024) << 25,
        KEY | tw / 2 << 16, 0x80004000u | 16u * u | 16u * v << 16, from, to};
    uint32_t box[RECORD_WORDS] = {0x01000000 | rgb, 0x4000 | from, to};
    const uint32_t *fields = texture ? sprite : box;
    for (unsigned i = 0; i < RECORD_WORDS; ++i) {
        if (r[i] != fields[i]) record_dirty[id] = 1;
        r[i] = fields[i];
    }
    unsigned bx0 = x / 32, by0 = y / 32, bx1 = (x+w-1) / 32, by1 = (y+h-1) / 32;
    starts[id][0] = bx0; starts[id][1] = by0; starts[id][2] = bx1; starts[id][3] = by1;
    for (unsigned by = by0; by <= by1; ++by)
        for (unsigned bx = bx0; bx <= bx1; ++bx) ++count[by * BINS_X + bx];
    return 1;
}

static uint32_t bg_tile_key(unsigned strip, unsigned row, unsigned side) {
    const uint8_t *nt = ppu.nametable + (strip >> 4) * 1024;
    unsigned col = (strip & 15) * 2 + side;
    unsigned attr = nt[960 + (row >> 2) * 8 + (col >> 2)];
    unsigned pal = (attr >> (((row & 2) << 1) + (col & 2))) & 3;
    unsigned tile = nt[row * 32 + col] + ((ppu.ctrl & 16) << 4);
    return blank_tile[tile] ? 0 : tile_key(tile, pal * 4);
}

static int background(int scroll, int top, int bottom) {
    int min_x = ppu.mask & 2 ? LEFT : LEFT + 16;
    int x = LEFT - 2 * (scroll & 15);
    unsigned strip = scroll >> 4;
    while (x < RIGHT) {
        unsigned col = strip++ & 31;
        uint32_t base = BACKGROUNDS + col * STRIP_W * STRIP_H * 2;
        int lclip = x < min_x ? min_x : x, rclip = x + STRIP_W > RIGHT ? RIGHT : x + STRIP_W;
        int run_start = -1, last = (bottom - 1) / BLOCK_H;
        for (int row = top / BLOCK_H; lclip < rclip && row <= last + 1; ++row) {
            uint32_t l = 0, r = 0;
            if (row <= last) {
                l = bg_tile_key(col, row, 0);
                r = bg_tile_key(col, row, 1);
            }
            if (!(l | r)) {
                if (run_start >= 0) {
                    int y = run_start * BLOCK_H;
                    if (y < top) y = top;
                    int end = row * BLOCK_H;
                    if (end > bottom) end = bottom;
                    if (!gpu_draw(base, STRIP_W, STRIP_H, lclip, y, rclip-lclip, end-y,
                                  lclip-x, y, 0)) return 0;
                    run_start = -1;
                }
                continue;
            }
            if (run_start < 0) run_start = row;
            if (bg_cache[col][row][0] == l && bg_cache[col][row][1] == r) continue;
            decode_tile(pixels, STRIP_W, l, 0);
            decode_tile(pixels + 16, STRIP_W, r, 0);
            if (!video_upload(base + row * sizeof pixels, pixels, sizeof pixels)) return 0;
            scene_dirty = 1;
            bg_cache[col][row][0] = l;
            bg_cache[col][row][1] = r;
        }
        x += STRIP_W;
    }
    return 1;
}

static uint8_t sprite_rows[64];

static void evaluate_sprites(void) {
    uint8_t line_count[240] = {0};
    for (unsigned i = 0; i < 64; ++i) {
        unsigned y = ppu.oam[4*i] + 1u;
        unsigned active = 0;
        for (unsigned row = 0; row < 8 && y + row < 240; ++row)
            if (line_count[y+row]++ < 8) active |= 1u << row;
        sprite_rows[i] = active;
    }
}

static int sprites(unsigned behind) {
    for (int i = 63; i >= 0; --i) {
        const uint8_t *oam = ppu.oam + 4*i;
        unsigned visible = sprite_rows[i];
        if (!visible || (oam[2] & 32u) != behind) continue;
        int x = LEFT + 2 * oam[3], y = 2 * (oam[0] + 1);
        int l = !(ppu.mask & 4) && x < LEFT + 16 ? LEFT + 16 : x;
        int r = x+16 < RIGHT ? x+16 : RIGHT;
        if (l >= r) continue;
        unsigned tile = oam[1] + ((ppu.ctrl & 8) << 5);
        if (blank_tile[tile]) continue;
        unsigned flip = oam[2] >> 6, pal = oam[2] & 3;
        unsigned variant = 4 * pal + flip;
        uint32_t key = tile_key(tile, 16 + pal * 4);
        uint32_t base = SPRITES + (tile * 16 + variant) * 512;
        if (sprite_cache[tile][variant] != key) {
            decode_tile(pixels, 16, key, flip);
            if (!video_upload(base, pixels, 512)) return 0;
            scene_dirty = 1;
            sprite_cache[tile][variant] = key;
        }
        unsigned row = 0;
        while (row < 8) {
            while (row < 8 && !(visible & (1u << row))) ++row;
            unsigned start = row;
            while (row < 8 && (visible & (1u << row))) ++row;
            if (start < row && !gpu_draw(base, 16, 16, l, y + 2*start, r-l,
                                         2*(row-start), l-x, 2*start, 0)) return 0;
        }
    }
    return 1;
}

static int pass_word_changed(unsigned word) {
    return word >= pass_words_sent || pass[word] != pass_sent[word];
}

static int upload_pass(unsigned words) {
    unsigned i = 0;
    while (i < words) {
        if (!pass_word_changed(i)) { ++i; continue; }
        unsigned start = i, end = i + 1;
        // Coalesce nearby edits into one packet while retaining unchanged ranges.
        for (++i; i < words && i - start < 239 && i - end < 6; ++i)
            if (pass_word_changed(i)) end = i + 1;
        if (!video_upload(PASS + start * 4, pass + start, (end - start) * 4)) return 0;
        for (unsigned j = start; j < end; ++j) pass_sent[j] = pass[j];
        if (end > pass_words_sent) pass_words_sent = end;
        i = end;
    }
    return 1;
}

static int submit_frame(unsigned target) {
    unsigned index = 8 + 2 * BINS;
    for (unsigned i = 0; i < BINS; ++i) {
        if (index + count[i] > sizeof pass / sizeof *pass) { gpu_fault = -2; return 0; }
        cursor[i] = index;
        pass[8 + 2*i] = count[i] ? PASS + index * 4 : 0;
        pass[9 + 2*i] = count[i];
        index += count[i];
    }
    for (unsigned i = 0; i < draw_count; ++i) {
        if (record_dirty[i]) {
            unsigned end = i + 1; // Neighbors go in one upload.
            while (end < draw_count && record_dirty[end]) ++end;
            if (!video_upload(RECORDS + i * RECORD_BYTES, records[i], (end - i) * RECORD_BYTES)) return 0;
            for (unsigned j = i; j < end; ++j) record_dirty[j] = 0;
            scene_dirty = 1;
        }
        /* A tile lists the record's address and its length in words. */
        uint32_t addr = (RECORDS + i * RECORD_BYTES) | (records[i][0] >> 24 == 1 ? 3u : 6u) << 24;
        for (unsigned y = starts[i][1]; y <= starts[i][3]; ++y)
            for (unsigned x = starts[i][0]; x <= starts[i][2]; ++x)
                pass[cursor[y*BINS_X+x]++] = addr;
    }
    pass[0] = 0x3153504e;
    pass[1] = target;
    pass[2] = 7; // Clear color and discard depth after this 2D pass.
    pass[5] = PASS + 32;
    pass[6] = BINS;
    if (last_pass_words != index) scene_dirty = 1;
    if (!scene_dirty) {
        for (unsigned i = 2; i < index && !scene_dirty; ++i)
            scene_dirty = pass_word_changed(i);
        if (!scene_dirty) return 1;
    }
    if (!upload_pass(index) || !video_can_upload()) return 0;
    uint32_t addr = PASS;
    int result = gpu_call(GPU_PASS, &addr, 1);
    if (result) { gpu_fault = result; return 0; }
    gpu_pending = (int)target + 1;
    scene_dirty = 0;
    last_pass_words = index;
    return 1;
}

static int video_service(void) {
    int ready = gpu_call(GPU_READY, 0, 0);
    if (ready < 0) { gpu_fault = ready; return 0; }
    if (ready != 1) return 0;
    if (gpu_pending > 0) {
        uint32_t args[] = {gpu_pending - 1, ++gpu_token};
        int result = gpu_call(GPU_PRESENT, args, 2);
        if (result < 0) gpu_fault = result;
        if (result == 1) gpu_pending = -1;
        return 0;
    }
    gpu_pending = 0;
    return 1;
}

static int video_frame(uint32_t deadline) {
    video_deadline = deadline;
    int target = gpu_call(GPU_BACK, 0, 0);
    if ((unsigned)target > 1) { gpu_fault = target < 0 ? target : -2; return 0; }
    draw_count = 0;
    for (unsigned i = 0; i < BINS; ++i) count[i] = 0;
    pass[3] = rgb565(nes_palette[ppu.palette[0] & (ppu.mask & 1 ? 0x30 : 0x3f)]);
    if (pass[3] && (!gpu_draw(0, 0, 0, 0, 0, LEFT, HEIGHT, 0, 0, 0) ||
                    !gpu_draw(0, 0, 0, RIGHT, 0, WIDTH-RIGHT, HEIGHT, 0, 0, 0))) return 0;
    if (ppu.mask & 16) {
        evaluate_sprites();
        if (!sprites(32)) return 0;
    }
    if (ppu.mask & 8) {
        int split = ppu.split * 2;
        if (split && !background(0, 0, split)) return 0;
        if (split < HEIGHT && !background(ppu.scroll, split, HEIGHT)) return 0;
    }
    if ((ppu.mask & 16) && !sprites(0)) return 0;
    return submit_frame(target);
}
