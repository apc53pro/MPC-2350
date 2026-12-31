/* console.h: an 80x30 text console for NARM programs on the MPC-2350 (Nano GPU, 640x480).
 *
 *   #include "console.h"
 *   int main() {
 *       con_init();
 *       con_puts("Hello, world!\n");
 *       con_getkey();            // shows the screen and waits for a key
 *       return 0;
 *   }
 *
 * Text goes into a character grid in CPU memory. con_present() (called by
 * con_getkey, con_gets, con_sleep, and by con_putc at most every 40 ms)
 * shows it. Each text row is rendered once into a 640x16 image kept in GPU
 * memory, keyed by its exact contents: a frame is one copy per row, and only
 * rows whose contents were never shown before are uploaded. con_split(col)
 * caches the columns left and right of `col` separately, for programs with a
 * side panel: scrolling one side then does not redraw the other.
 *
 * GPU heap use: CON_HEAP_BASE .. + (CON_SLOTS + 1) * 20480 bytes. Define
 * CON_HEAP_BASE and CON_SLOTS before including this file to move or shrink it.
 *
 * Mouse (optional): con_mouse_enable(1) draws a pointer and makes
 * con_poll_key/con_getkey also return CON_KEY_MOUSE for button presses and
 * releases, wheel turns, and moves while a button is held (plain moves only
 * move the pointer). The event is in conMouseType, conMouseX/Y (pixels),
 * conMouseButtons, conMouseChanged, conMouseWheel and conMouseTime.
 */
#ifndef CON_H
#define CON_H

#include "con_font.h"

#define CON_COLS 80
#define CON_ROWS 30
#ifndef CON_HEAP_BASE
#define CON_HEAP_BASE 0x280000
#endif
#ifndef CON_SLOTS
#define CON_SLOTS 160            /* cached row images: 160 x 20 KB = 3.2 MB */
#endif
#define CON_ROW_BYTES 20480      /* 640 x 16 pixels, RGB565 */
#define CON_UPLOAD_CHUNK 952     /* bytes per write (firmware limit 956) */

/* colors (palette indexes) */
#define CON_BLACK 0
#define CON_BLUE 1
#define CON_GREEN 2
#define CON_CYAN 3
#define CON_RED 4
#define CON_MAGENTA 5
#define CON_BROWN 6
#define CON_LIGHTGRAY 7
#define CON_DARKGRAY 8
#define CON_LIGHTBLUE 9
#define CON_LIGHTGREEN 10
#define CON_LIGHTCYAN 11
#define CON_LIGHTRED 12
#define CON_LIGHTMAGENTA 13
#define CON_YELLOW 14
#define CON_WHITE 15

/* con_getkey() results: characters are returned as themselves (Enter is
 * '\n', Backspace 8, Tab 9, Escape 27, Ctrl+letter 1..26); other keys are
 * 0x100 + their HID key ID. */
#define CON_KEY_F1 0x13A
#define CON_KEY_F2 0x13B
#define CON_KEY_F3 0x13C
#define CON_KEY_F4 0x13D
#define CON_KEY_F5 0x13E
#define CON_KEY_F6 0x13F
#define CON_KEY_F7 0x140
#define CON_KEY_F8 0x141
#define CON_KEY_F9 0x142
#define CON_KEY_F10 0x143
#define CON_KEY_F11 0x144
#define CON_KEY_F12 0x145
#define CON_KEY_INSERT 0x149
#define CON_KEY_HOME 0x14A
#define CON_KEY_PAGEUP 0x14B
#define CON_KEY_DELETE 0x14C
#define CON_KEY_END 0x14D
#define CON_KEY_PAGEDOWN 0x14E
#define CON_KEY_RIGHT 0x14F
#define CON_KEY_LEFT 0x150
#define CON_KEY_DOWN 0x151
#define CON_KEY_UP 0x152

/* mouse events (con_mouse_enable) */
#define CON_KEY_MOUSE 0x200
#define CON_MOUSE_LEFT 1
#define CON_MOUSE_RIGHT 2
#define CON_MOUSE_MIDDLE 4
#define CON_MOUSE_MOVE 1         /* conMouseType bits */
#define CON_MOUSE_PRESS 2
#define CON_MOUSE_RELEASE 4
#define CON_MOUSE_WHEEL 8        /* conMouseWheel < 0: away from you (up) */

/* modifier bits of the last key (con_key_mods) */
#define CON_MOD_SHIFT 1
#define CON_MOD_CTRL 2
#define CON_MOD_ALT 4

unsigned short conPalette[16] = {
    0x0000, 0x0015, 0x0540, 0x0555, 0xA800, 0xA815, 0xAAA0, 0xAD55,
    0x52AA, 0x52BF, 0x57EA, 0x57FF, 0xFAAA, 0xFABF, 0xFFEA, 0xFFFF
};

/* the character grid */
unsigned char conChar[CON_ROWS][CON_COLS];
unsigned char conAttr[CON_ROWS][CON_COLS];   /* fg | bg << 4 */
int conX;
int conY;
int conColor = 0x17;                         /* light gray on blue */
int conCursorOn = 1;
int conCursorColor = CON_YELLOW;
int conDirty = 1;
int conReady;
int conFailed;
int conCloseRequested;
int conKeyMods;
unsigned conLastPresent;
unsigned conFocusGained;                     /* times the program got the screen (back) */

/* GPU row cache */
int conSplit;                                /* column where rows are cut in two, 0 = whole rows */
unsigned char conSlotKey[CON_SLOTS][CON_COLS * 2];
int conSlotCols[CON_SLOTS];                  /* width of the image, in characters */
unsigned conSlotHash[CON_SLOTS];
int conSlotValid[CON_SLOTS];
unsigned conSlotStamp[CON_SLOTS];
int conRowSlot[CON_ROWS][2];                 /* slots shown in each row last frame */
unsigned conFrame;
int conCursorUploaded;
unsigned short conRowPix[640 * 16];
unsigned conCopy[14];
unsigned conUploads;                         /* rows uploaded since start (statistics) */

/* mouse */
int conMouseOn;
int conMouseConnected;
int conPointerDirty;
int conMouseX;                               /* pointer position, pixels */
int conMouseY;
unsigned conMouseButtons;                    /* CON_MOUSE_LEFT | ... held now */
unsigned conMouseType;                       /* the event con_poll_key returned */
unsigned conMouseChanged;                    /* buttons that changed in it */
int conMouseWheel;
unsigned conMouseTime;                       /* its time stamp, microseconds */
unsigned short conPointerPix[24 * 48];       /* the cells under the pointer, with it drawn in */
/* the arrow, 11 x 17: X black, o white */
char conArrow[] =
    "X          "
    "XX         "
    "XoX        "
    "XooX       "
    "XoooX      "
    "XooooX     "
    "XoooooX    "
    "XooooooX   "
    "XoooooooX  "
    "XooooooooX "
    "XoooooXXXXX"
    "XooXooX    "
    "XoX XooX   "
    "XX  XooX   "
    "X    XooX  "
    "     XooX  "
    "      XX   ";

void con_present();

/* ---- grid ---- */
void con_clear()
{
    int r;
    int c;
    for (r = 0; r < CON_ROWS; r++)
        for (c = 0; c < CON_COLS; c++) { conChar[r][c] = ' '; conAttr[r][c] = (unsigned char)conColor; }
    conX = 0;
    conY = 0;
    conDirty = 1;
}

void con_color(int fg, int bg)
{
    conColor = (fg & 15) | ((bg & 15) << 4);
}

void con_goto(int col, int row)
{
    if (col < 0) col = 0;
    if (col >= CON_COLS) col = CON_COLS - 1;
    if (row < 0) row = 0;
    if (row >= CON_ROWS) row = CON_ROWS - 1;
    conX = col;
    conY = row;
    conDirty = 1;
}

void con_show_cursor(int on)
{
    conCursorOn = on;
    conDirty = 1;
}

/* Sets one cell without moving the cursor. */
void con_set(int col, int row, int ch, int attr)
{
    if (col < 0 || col >= CON_COLS || row < 0 || row >= CON_ROWS) return;
    conChar[row][col] = (unsigned char)ch;
    conAttr[row][col] = (unsigned char)attr;
    conDirty = 1;
}

/* Writes a string at a position with an attribute; returns the next column. */
int con_write(int col, int row, char *s, int attr)
{
    while (*s && col < CON_COLS) { con_set(col, row, *s, attr); col++; s++; }
    return col;
}

/* Fills cells from col to the end of the row. */
void con_fill(int col, int row, int ch, int attr)
{
    while (col < CON_COLS) { con_set(col, row, ch, attr); col++; }
}

void con_scroll()
{
    int r;
    int c;
    for (r = 1; r < CON_ROWS; r++)
        for (c = 0; c < CON_COLS; c++) { conChar[r - 1][c] = conChar[r][c]; conAttr[r - 1][c] = conAttr[r][c]; }
    for (c = 0; c < CON_COLS; c++) { conChar[CON_ROWS - 1][c] = ' '; conAttr[CON_ROWS - 1][c] = (unsigned char)conColor; }
    conDirty = 1;
}

void con_newline()
{
    conX = 0;
    conY++;
    if (conY >= CON_ROWS) { con_scroll(); conY = CON_ROWS - 1; }
}

void con_putc(int c)
{
    if (c == '\n') con_newline();
    else if (c == '\r') conX = 0;
    else if (c == '\t') { do { con_putc(' '); } while (conX & 7); return; }
    else if (c == 8) { if (conX > 0) conX--; }
    else {
        if (conX >= CON_COLS) con_newline();
        conChar[conY][conX] = (unsigned char)c;
        conAttr[conY][conX] = (unsigned char)conColor;
        conX++;
    }
    conDirty = 1;
    if (conReady && narm_millis() - conLastPresent >= 40u) con_present();
}

void con_puts(char *s)
{
    while (*s) con_putc(*s++);
}

void con_uint(unsigned v)
{
    char t[12];
    int n = 0;
    do { t[n++] = (char)('0' + v % 10u); v = v / 10u; } while (v);
    while (n) con_putc(t[--n]);
}

void con_int(int v)
{
    if (v < 0) { con_putc('-'); con_uint(0u - (unsigned)v); }
    else con_uint((unsigned)v);
}

void con_hex(unsigned v, int digits)
{
    int i;
    for (i = digits - 1; i >= 0; i--) con_putc("0123456789ABCDEF"[(v >> (4 * i)) & 15u]);
}

/* Prints a float with a fixed number of decimals (0..6). */
void con_float(float f, int decimals)
{
    if (f != f) { con_puts("nan"); return; }
    if (f < 0) { con_putc('-'); f = -f; }
    if (f > 4000000000.0f) { con_puts("inf"); return; }
    float scale = 1.0f;
    int i;
    for (i = 0; i < decimals; i++) scale = scale * 10.0f;
    unsigned whole = (unsigned)f;
    unsigned frac = (unsigned)((f - (float)whole) * scale + 0.5f);
    if ((float)frac >= scale) { whole++; frac = 0; }
    con_uint(whole);
    if (decimals > 0) {
        con_putc('.');
        char t[8];
        for (i = decimals - 1; i >= 0; i--) { t[i] = (char)('0' + frac % 10u); frac = frac / 10u; }
        for (i = 0; i < decimals; i++) con_putc(t[i]);
    }
}

/* ---- GPU ---- */
void con_invalidate()
{
    int i;
    for (i = 0; i < CON_SLOTS; i++) conSlotValid[i] = 0;
    for (i = 0; i < CON_ROWS; i++) { conRowSlot[i][0] = -1; conRowSlot[i][1] = -1; }
    conCursorUploaded = 0;
    conFailed = 0;
    conDirty = 1;
}

int con_upload(unsigned addr, unsigned char *p, int bytes)
{
    int done = 0;
    while (done < bytes) {
        int n = bytes - done;
        if (n > CON_UPLOAD_CHUNK) n = CON_UPLOAD_CHUNK;
        if (narm_gpu_write_heap(addr + (unsigned)done, p + done, (unsigned)n) < 0) return 0;
        done += n;
    }
    return 1;
}

/* Draws cell (c, r) into p, a buffer with `pitch` pixels per line. */
void con_render_cell(int c, int r, unsigned short *p, int pitch)
{
    int y;
    int ch = conChar[r][c];
    int a = conAttr[r][c];
    unsigned short fg = conPalette[a & 15];
    unsigned short bg = conPalette[(a >> 4) & 15];
    if (ch < 32 || ch > 126) ch = ch == 0 ? ' ' : '?';
    unsigned char *g = conFont + (ch - 32) * 16;
    for (y = 0; y < 16; y++) {
        int bits = g[y];
        p[0] = (bits & 0x80) ? fg : bg;
        p[1] = (bits & 0x40) ? fg : bg;
        p[2] = (bits & 0x20) ? fg : bg;
        p[3] = (bits & 0x10) ? fg : bg;
        p[4] = (bits & 0x08) ? fg : bg;
        p[5] = (bits & 0x04) ? fg : bg;
        p[6] = (bits & 0x02) ? fg : bg;
        p[7] = (bits & 0x01) ? fg : bg;
        p += pitch;
    }
}

/* Rows are cached in one or two pieces (see con_split): columns c0..c1-1. */
void con_render_row(int r, int c0, int c1)
{
    int c;
    for (c = c0; c < c1; c++) con_render_cell(c, r, conRowPix + (c - c0) * 8, (c1 - c0) * 8);
}

unsigned con_row_hash(int r, int c0, int c1)
{
    unsigned h = 2166136261u;
    int c;
    for (c = c0; c < c1; c++) {
        h = (h ^ conChar[r][c]) * 16777619u;
        h = (h ^ conAttr[r][c]) * 16777619u;
    }
    return h;
}

int con_slot_matches(int s, int r, int c0, int c1)
{
    int c;
    int n = c1 - c0;
    unsigned char *k = conSlotKey[s];
    if (conSlotCols[s] != n) return 0;
    for (c = 0; c < n; c++) {
        if (k[c] != conChar[r][c0 + c] || k[CON_COLS + c] != conAttr[r][c0 + c]) return 0;
    }
    return 1;
}

/* Returns the slot holding the image of row r, columns c0..c1-1, uploading
 * it if needed; -1 on failure. */
int con_row_image(int r, int c0, int c1)
{
    unsigned h = con_row_hash(r, c0, c1);
    int n = c1 - c0;
    int s;
    for (s = 0; s < CON_SLOTS; s++) {
        if (conSlotValid[s] && conSlotHash[s] == h && con_slot_matches(s, r, c0, c1)) {
            conSlotStamp[s] = conFrame;
            return s;
        }
    }
    /* least recently used slot not used in this frame */
    int victim = -1;
    for (s = 0; s < CON_SLOTS; s++) {
        if (!conSlotValid[s]) { victim = s; break; }
        if (conSlotStamp[s] == conFrame) continue;
        if (victim < 0 || conSlotStamp[s] < conSlotStamp[victim]) victim = s;
    }
    if (victim < 0) return -1;
    con_render_row(r, c0, c1);
    conSlotValid[victim] = 0;
    if (!con_upload(CON_HEAP_BASE + (unsigned)victim * CON_ROW_BYTES, (unsigned char *)conRowPix, n * 256)) return -1;
    int c;
    for (c = 0; c < n; c++) {
        conSlotKey[victim][c] = conChar[r][c0 + c];
        conSlotKey[victim][CON_COLS + c] = conAttr[r][c0 + c];
    }
    conSlotCols[victim] = n;
    conSlotHash[victim] = h;
    conSlotValid[victim] = 1;
    conSlotStamp[victim] = conFrame;
    conUploads++;
    return victim;
}

int con_copy(unsigned base, int w, int h, int x, int y, unsigned target)
{
    conCopy[0] = 1;                 /* from the GPU heap */
    conCopy[1] = 0;
    conCopy[2] = target;
    conCopy[3] = 0;
    conCopy[4] = 0;
    conCopy[5] = (unsigned)x;
    conCopy[6] = (unsigned)y;
    conCopy[7] = (unsigned)w;
    conCopy[8] = (unsigned)h;
    conCopy[9] = base;
    conCopy[10] = (unsigned)w;
    conCopy[11] = (unsigned)h;
    conCopy[12] = (unsigned)w * 2u;
    conCopy[13] = 0;
    return narm_gpu_copy_rect(conCopy) >= 0;
}

/* Caches the columns left and right of `col` as separate images (0: whole
 * rows). For screens with a side panel. */
void con_split(int col)
{
    if (col < 0 || col >= CON_COLS) col = 0;
    conSplit = col;
    conDirty = 1;
}

/* ---- mouse ---- */
/* Reads the pointer position and buttons now (start, focus, resync). */
void con_mouse_sync()
{
    int st[4];
    if (narm_mouse_get_state(st) != 0) { conMouseConnected = 0; return; }
    conMouseX = st[0];
    conMouseY = st[1];
    conMouseButtons = (unsigned)st[2] & 7u;
    conMouseConnected = (st[3] & 1) != 0;
    conPointerDirty = 1;
}

void con_mouse_enable(int on)
{
    conMouseOn = on;
    if (on) con_mouse_sync();
    conDirty = 1;
}

/* The cells under the pointer, with the arrow drawn over them, as one small
 * image copied on top of the frame: no transparency needed. */
void con_draw_pointer(int target)
{
    int x = conMouseX;
    int y = conMouseY;
    if (x < 0) x = 0;
    if (x > 639) x = 639;
    if (y < 0) y = 0;
    if (y > 479) y = 479;
    int c0 = x / 8;
    int r0 = y / 16;
    int c1 = (x + 10) / 8;
    int r1 = (y + 16) / 16;
    if (c1 >= CON_COLS) c1 = CON_COLS - 1;
    if (r1 >= CON_ROWS) r1 = CON_ROWS - 1;
    int w = (c1 - c0 + 1) * 8;
    int h = (r1 - r0 + 1) * 16;
    int r;
    int c;
    for (r = r0; r <= r1; r++)
        for (c = c0; c <= c1; c++)
            con_render_cell(c, r, conPointerPix + (r - r0) * 16 * w + (c - c0) * 8, w);
    int ax;
    int ay;
    for (ay = 0; ay < 17; ay++) {
        int py = y + ay - r0 * 16;
        if (py >= h) break;
        for (ax = 0; ax < 11; ax++) {
            int px = x + ax - c0 * 8;
            int k = conArrow[ay * 11 + ax];
            if (px >= w || k == ' ') continue;
            conPointerPix[py * w + px] = k == 'X' ? 0x0000 : 0xFFFF;
        }
    }
    unsigned base = CON_HEAP_BASE + (unsigned)CON_SLOTS * CON_ROW_BYTES + 64u;
    if (!con_upload(base, (unsigned char *)conPointerPix, w * h * 2)) return;
    con_copy(base, w, h, c0 * 8, r0 * 16, (unsigned)target);
}

void con_poll_events()
{
    int guard = 0;
    for (;;) {
        int e = narm_poll_system_event();
        if (e <= 0 || guard++ > 16) break;
        if (e == 1 || e == 5) {                       /* focus gained, redraw requested */
            con_invalidate();
            if (e == 1) conFocusGained++;
            if (conMouseOn) con_mouse_sync();
        }
        else if (e == 3) conCloseRequested = 1;       /* close requested */
    }
}

/* Shows the grid if anything changed. */
void con_present()
{
    con_poll_events();
    conLastPresent = narm_millis();
    if (!(conDirty || conPointerDirty) || !conReady) return;
    if (!narm_has_focus()) return;
    conFrame++;
    int r;
    for (r = 0; r < CON_ROWS; r++) {
        int s = con_row_image(r, conSplit, CON_COLS);
        if (s < 0) { conFailed = 1; return; }
        conRowSlot[r][1] = s;
        if (conSplit) {
            s = con_row_image(r, 0, conSplit);
            if (s < 0) { conFailed = 1; return; }
            conRowSlot[r][0] = s;
        }
    }
    unsigned cursorBase = CON_HEAP_BASE + (unsigned)CON_SLOTS * CON_ROW_BYTES;
    if (!conCursorUploaded) {
        unsigned short bar[16];
        int i;
        for (i = 0; i < 16; i++) bar[i] = conPalette[conCursorColor & 15];
        if (!con_upload(cursorBase, (unsigned char *)bar, 32)) { conFailed = 1; return; }
        conCursorUploaded = 1;
    }
    int target = narm_gpu_back_target();
    if (target < 0) { conFailed = 1; return; }
    int x = conSplit * 8;
    for (r = 0; r < CON_ROWS; r++) {
        if (!con_copy(CON_HEAP_BASE + (unsigned)conRowSlot[r][1] * CON_ROW_BYTES, 640 - x, 16, x, r * 16, (unsigned)target)) { conFailed = 1; return; }
        if (x && !con_copy(CON_HEAP_BASE + (unsigned)conRowSlot[r][0] * CON_ROW_BYTES, x, 16, 0, r * 16, (unsigned)target)) { conFailed = 1; return; }
    }
    if (conCursorOn && conX < CON_COLS)
        con_copy(cursorBase, 8, 2, conX * 8, conY * 16 + 14, (unsigned)target);
    if (conMouseOn && conMouseConnected) con_draw_pointer(target);
    if (narm_gpu_present((unsigned)target, conFrame) < 0) { conFailed = 1; return; }
    conDirty = 0;
    conPointerDirty = 0;
}

void con_init()
{
    con_invalidate();
    conFrame = 0;
    con_clear();
    conReady = 1;
    conLastPresent = narm_millis();
}

/* ---- keyboard ---- */
/* Returns a key (see CON_KEY_*), or 0 when none is waiting. */
int con_poll_key()
{
    unsigned key = 0;
    unsigned action = 0;
    unsigned mods = 0;
    unsigned ch = 0;
    con_poll_events();
    if (conMouseOn) {
        int ev[9];
        while (narm_mouse_poll_event(ev) == 1) {
            unsigned t = (unsigned)ev[0];
            if (t & 64u) { con_mouse_sync(); continue; }           /* events were lost */
            if (t & 16u) conMouseConnected = 1;
            if (t & 32u) conMouseConnected = 0;
            if (ev[1] != conMouseX || ev[2] != conMouseY || (t & 48u)) conPointerDirty = 1;
            conMouseX = ev[1];
            conMouseY = ev[2];
            conMouseButtons = (unsigned)ev[6] & 7u;
            if ((t & 14u) || ((t & 1u) && conMouseButtons)) {
                conMouseType = t;
                conMouseChanged = (unsigned)ev[7] & 7u;
                conMouseWheel = ev[5];
                conMouseTime = (unsigned)ev[8];
                return CON_KEY_MOUSE;
            }
        }
    }
    while (narm_next_key_event(&key, &action, &mods, &ch) == 1) {
        if (action == 2) continue;                    /* release */
        conKeyMods = (int)(mods & 7u);
        if ((mods & 2u) && key >= 4u && key <= 0x1Du) return (int)(key - 3u);   /* Ctrl+letter */
        if (key == 0x28u) return '\n';
        if (key == 0x2Au) return 8;
        if (key == 0x2Bu) return 9;
        if (key == 0x29u) return 27;
        if (ch >= 32u && ch < 127u) return (int)ch;
        if (key >= 0x3Au && key <= 0x52u) return 0x100 + (int)key;
    }
    return 0;
}

/* Shows the screen and waits for a key. */
int con_getkey()
{
    for (;;) {
        con_present();
        int k = con_poll_key();
        if (k) return k;
        if (conCloseRequested) return 27;
        narm_sleep_ms(10);
    }
    return 0;
}

int con_key_mods() { return conKeyMods; }

/* Like con_getkey, but returns 0 after `ms` milliseconds without a key. */
int con_getkey_timeout(int ms)
{
    unsigned t0 = narm_millis();
    for (;;) {
        con_present();
        int k = con_poll_key();
        if (k) return k;
        if (conCloseRequested) return 27;
        if ((int)(narm_millis() - t0) >= ms) return 0;
        narm_sleep_ms(10);
    }
    return 0;
}

/* Shows the screen and waits `ms` milliseconds. */
void con_sleep(int ms)
{
    con_present();
    narm_sleep_ms(ms);
}

/* Reads a line with echo and editing (Backspace). Returns its length. */
int con_gets(char *buf, int cap)
{
    int n = 0;
    for (;;) {
        int k = con_getkey();
        if (k == '\n' || k == 27) break;
        if (k == 8) {
            if (n > 0) { n--; con_putc(8); con_putc(' '); con_putc(8); }
            continue;
        }
        if (k >= 32 && k < 127 && n < cap - 1) { buf[n++] = (char)k; con_putc(k); }
    }
    buf[n] = 0;
    con_putc('\n');
    return n;
}

/* Parses a decimal integer from a line read with con_gets. */
int con_atoi(char *s)
{
    int neg = 0;
    int v = 0;
    while (*s == ' ') s++;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return neg ? -v : v;
}

#endif
