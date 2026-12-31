/* ide.c: the NCC IDE - write, build and run C programs on the MPC-2350.
 *
 * F7 compiles the file in the editor to a .narm image next to it, F5 builds
 * and runs it. Errors jump to their line. A panel on the left shows a folder
 * as a tree of files; each open file has a tab.
 *
 * The compiler is a separate program, ncc.narm, in the IDE's folder. A build
 * writes the job to ncc_args.txt there, starts ncc.narm (the IDE is
 * suspended until it exits) and reads ncc_result.txt back. The compiler's
 * memory is therefore only in use while a build runs.
 *
 * The text has no size limit: it is a chain of 4 KB blocks in paged memory
 * (ncc_vm.tch, the compiler's pager), and pages that do not fit in RAM go to
 * swap files (<IDE folder>/ide_sNN.tmp). The clipboard is a second chain, and
 * so is the text of every other tab with unsaved changes.
 *
 * ide_tree.h   folder listings
 * ide_tabs.h   the open files
 * ide_panel.h  the file panel and the folder picker
 * ide_help.h   the help pages (F1), with every built-in function
 *
 * Build on the PC with either compiler (from the NARM_IDE folder):
 *   host/ncc_host.exe -o build/ide.narm ide/ide.c --stack 32768
 *   narmcc ide/ide.c -o build/ide.narm --stack-bytes 32768 --preemptive -O1
 * The source stays inside the subset ncc accepts, so ncc can build it too.
 */
#include "../lib/console.h"

#define PATH_MAX 128
#define NCC_PATH_MAX PATH_MAX
#define NCC_VM_FRAMES 16             /* 64 KB of text pages in RAM */
#define VM_FILE_PREFIX "/ide_s"
#include "../ncc/ncc_vm.tch"

#define ED_TOP 1                 /* first screen row of the text area */
#define ED_ROWS 27               /* text rows */
#define ED_GUTTER 6              /* line numbers: 5 digits and a space */
#define ROW_MSG 28
#define ROW_STATUS 29
#define TAB_WIDTH 4

/* colors: fg | bg << 4 */
#define A_TEXT 0x1F              /* white on blue */
#define A_KEYWORD 0x1E           /* yellow */
#define A_COMMENT 0x17           /* light gray */
#define A_STRING 0x1B            /* light cyan */
#define A_NUMBER 0x1D            /* light magenta */
#define A_PREPROC 0x1A           /* light green */
#define A_SEL 0x70               /* selection: black on light gray */
#define A_GUTTER 0x13            /* cyan on blue */
#define A_GUTTER_CUR 0x1E
#define A_GUTTER_ERR 0x4F        /* white on red */
#define A_BAR 0x30               /* black on cyan */
#define A_BAR_KEY 0x34           /* red on cyan */
#define A_MSG 0x1F
#define A_MSG_ERR 0x4F
#define A_MSG_OK 0x20            /* black on green */
#define A_PROMPT 0x70            /* black on light gray */
#define A_BAR_DIM 0x38           /* a preview's tab: dark gray on cyan */
#define A_TAB_CUR 0x1F
#define A_TAB_PREVIEW 0x17
#define A_PN 0x07                /* file panel: light gray on black */
#define A_PN_DIR 0x0F
#define A_PN_SOURCE 0x0B         /* C sources: light cyan */
#define A_PN_DIM 0x08            /* programs and temporary files */
#define A_PN_OPEN 0x0E           /* the file in the editor: yellow */
#define A_PN_EDGE 0x03
#define A_PN_SEL 0x30            /* selected row, with and without the focus */
#define A_PN_SEL_BG 0x80

/* HID key IDs for narm_key_down */
#define HID_LSHIFT 0xE1
#define HID_RSHIFT 0xE5
#define HID_LALT 0xE2
#define HID_RALT 0xE6

/* ---- editor state ---- */
int edCur;                       /* cursor: byte offset */
int edCurLine;                   /* cursor line, from 0 */
int edTop;                       /* offset of the first visible line */
int edTopLine;
int edLeft;                      /* first visible column */
int edWantCol;                   /* column kept by up/down */
int edModified;
int edPinned;                    /* 0: a preview, its tab goes to the next file opened */
int followCursor = 1;            /* scroll to the cursor before drawing */

char edPath[PATH_MAX];           /* path of the open file ("" = untitled) */
unsigned edStorage;
char ideDir[PATH_MAX];           /* the IDE's own folder */
unsigned ideStorage;
char ideOutPath[PATH_MAX];
int builtOk;                     /* the image matches the saved text */

/* the last build error: file, line from 0 (-1: none) and text */
char errPath[PATH_MAX];
unsigned errStorage;
int errLine = -1;
char errText[CON_COLS + 1];

/* the file panel: columns 0..edX-1 */
int edX;                         /* where the editor starts, 0 without the panel */
int edCols;                      /* text columns */
int pnShown = 1;
int pnWidth = 22;
int pnFocus;                     /* keys go to the panel */
unsigned pnFocusSeen;            /* conFocusGained when the panel was last read */
int pnClickRow;                  /* for double clicks */

char msgText[CON_COLS + 1];
int msgAttr = A_MSG;
int lastWasCut;
char findText[64];
char ioBuf[4096];                /* file reads and writes */
char copyBuf[4096];              /* copies between and within texts */
int quitting;

/* selection: a range of text between selAnchor and the cursor, or (selBlock)
 * a rectangle of lines selALine..selCLine and columns selACol..selCCol */
int selAnchor = -1;
int selBlock;
int selALine;
int selACol;
int selCLine;
int selCCol;

/* clipboard kinds */
#define CLIP_TEXT 0
#define CLIP_LINES 1             /* whole lines (Ctrl+K): pasted above the cursor line */
#define CLIP_BLOCK 2             /* a rectangle: one piece per line */
int clipKind;

/* mouse */
#define DRAG_NONE 0
#define DRAG_TEXT 1
#define DRAG_LINES 2
#define DRAG_BLOCK 3
#define DRAG_WORDS 4
#define DRAG_PANEL 5             /* the edge of the file panel */
int dragMode;
int dragStart0;                  /* DRAG_LINES / DRAG_WORDS: the first unit's range */
int dragStart1;
unsigned lastClickTime;
int lastClickCol;
int lastClickRow;
int clickCount;

/* the clickable F-key labels of the status bar */
int barItemCol0[10];
int barItemCol1[10];
int barItemKey[10];
int barItems;

/* ---- small string helpers ---- */
void str_copy(char *d, char *s, int cap)
{
    int i = 0;
    while (s[i] && i < cap - 1) { d[i] = s[i]; i++; }
    d[i] = 0;
}

int str_len(char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

int str_eq(char *a, char *b)
{
    int i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return a[i] == b[i];
}

void str_utoa(unsigned v, char *out)
{
    char tmp[12];
    int n = 0;
    int i = 0;
    do { tmp[n++] = (char)('0' + v % 10u); v = v / 10u; } while (v);
    while (n) out[i++] = tmp[--n];
    out[i] = 0;
}

void str_cat(char *d, char *s, int cap)
{
    int n = str_len(d);
    int i = 0;
    while (s[i] && n < cap - 1) d[n++] = s[i++];
    d[n] = 0;
}

void str_cat_int(char *d, int v, int cap)
{
    char t[12];
    if (v < 0) { str_cat(d, "-", cap); v = -v; }
    str_utoa((unsigned)v, t);
    str_cat(d, t, cap);
}

void set_msg(char *s, int attr)
{
    str_copy(msgText, s, CON_COLS + 1);
    msgAttr = attr;
}

/* the pager reports swap file trouble here */
void ncc_error_line(char *msg, int file, int line)
{
    set_msg("Cannot use the IDE's swap file (is the card full?)", A_MSG_ERR);
}

/* ---- texts: chains of blocks ----
 * Block b's bytes are at b * BLK in TX_DATA; its record (length, newlines,
 * next, previous) at b * 16 in TX_META. Text 0 is the file being edited,
 * text 1 the clipboard. Each text keeps the block it last used, with that
 * block's offset and first line, so nearby access does not walk the chain. */
#define BLK 4096
#define TX_META 0
#define TX_DATA 1
#define BLEN(b) vm_r32(TX_META, (b) * 16)
#define SET_BLEN(b, v) vm_w32(TX_META, (b) * 16, (v))
#define BNL(b) vm_r32(TX_META, (b) * 16 + 4)
#define SET_BNL(b, v) vm_w32(TX_META, (b) * 16 + 4, (v))
#define BNEXT(b) vm_r32(TX_META, (b) * 16 + 8)
#define SET_BNEXT(b, v) vm_w32(TX_META, (b) * 16 + 8, (v))
#define BPREV(b) vm_r32(TX_META, (b) * 16 + 12)
#define SET_BPREV(b, v) vm_w32(TX_META, (b) * 16 + 12, (v))

#define DOC_TEXT 0
#define DOC_CLIP 1
int blkCount;                    /* block numbers handed out */
int blkFree = -1;                /* released blocks, chained through BNEXT */
int docHead[2];
int docTail[2];
int docLen[2];                   /* bytes */
int docNl[2];                    /* newlines */
int docCB[2];                    /* cached block, */
int docCS[2];                    /* its offset, */
int docCL[2];                    /* its first line */
int docCN[2];                    /* and its length */
char blkTmp[BLK];
char scanBuf[BLK];               /* scans that read the text a block at a time */

int blk_alloc()
{
    int b;
    if (blkFree >= 0) { b = blkFree; blkFree = BNEXT(b); }
    else b = blkCount++;
    SET_BLEN(b, 0);
    SET_BNL(b, 0);
    SET_BNEXT(b, -1);
    SET_BPREV(b, -1);
    return b;
}

void doc_cache_head(int d)
{
    docCB[d] = docHead[d];
    docCS[d] = 0;
    docCL[d] = 0;
    docCN[d] = BLEN(docHead[d]);
}

void doc_init(int d)
{
    int b = blk_alloc();
    docHead[d] = b;
    docTail[d] = b;
    docLen[d] = 0;
    docNl[d] = 0;
    doc_cache_head(d);
}

void doc_release_chain(int b)
{
    while (b >= 0) {
        int n = BNEXT(b);
        SET_BNEXT(b, blkFree);
        blkFree = b;
        b = n;
    }
}

/* Frees a text's blocks; it has none until it is given a chain again. */
void doc_release(int d)
{
    doc_release_chain(docHead[d]);
    docHead[d] = -1;
}

void doc_clear(int d)
{
    doc_release(d);
    doc_init(d);
}

/* inserts block nb after block b */
void doc_link_after(int d, int b, int nb)
{
    int n = BNEXT(b);
    SET_BPREV(nb, b);
    SET_BNEXT(nb, n);
    if (n >= 0) SET_BPREV(n, nb);
    SET_BNEXT(b, nb);
    if (docTail[d] == b) docTail[d] = nb;
}

void doc_unlink(int d, int b)
{
    int p = BPREV(b);
    int n = BNEXT(b);
    if (p >= 0) SET_BNEXT(p, n); else docHead[d] = n;
    if (n >= 0) SET_BPREV(n, p); else docTail[d] = p;
    SET_BNEXT(b, blkFree);
    blkFree = b;
}

/* Makes the cached block the one holding offset p (0 <= p <= length): the
 * cache covers p, or p is the end of the text and the cache is the last block. */
void doc_locate(int d, int p)
{
    int b = docCB[d];
    int s = docCS[d];
    int l = docCL[d];
    if (p < s && p < s - p) { b = docHead[d]; s = 0; l = 0; }
    else if (p > s && docLen[d] - p < p - s) {
        b = docTail[d];
        s = docLen[d] - BLEN(b);
        l = docNl[d] - BNL(b);
    }
    while (p < s) { b = BPREV(b); s -= BLEN(b); l -= BNL(b); }
    int n = BLEN(b);
    while (p >= s + n && BNEXT(b) >= 0) { s += n; l += BNL(b); b = BNEXT(b); n = BLEN(b); }
    docCB[d] = b;
    docCS[d] = s;
    docCL[d] = l;
    docCN[d] = n;
}

int doc_at(int d, int i)
{
    if (i < docCS[d] || i >= docCS[d] + docCN[d]) {
        if (i < 0 || i >= docLen[d]) return 0;
        doc_locate(d, i);
    }
    return (int)vm_r8(TX_DATA, docCB[d] * BLK + i - docCS[d]);
}

/* Copies n bytes from offset p into buf. */
void doc_read(int d, int p, char *buf, int n)
{
    while (n > 0) {
        doc_locate(d, p);
        int k = docCS[d] + docCN[d] - p;
        if (k <= 0) return;
        if (k > n) k = n;
        vm_read(TX_DATA, docCB[d] * BLK + p - docCS[d], (unsigned char *)buf, k);
        buf = buf + k;
        p += k;
        n -= k;
    }
}

int nl_count(char *s, int n)
{
    int k = 0;
    int i;
    for (i = 0; i < n; i++) if (s[i] == '\n') k++;
    return k;
}

void doc_insert(int d, int p, char *s, int n)
{
    while (n > 0) {
        doc_locate(d, p);
        int b = docCB[d];
        int o = p - docCS[d];
        int len = docCN[d];
        if (len + n <= BLK) {
            /* fits: move the rest of the block up */
            int t = len - o;
            if (t > 0) {
                vm_read(TX_DATA, b * BLK + o, (unsigned char *)blkTmp, t);
                vm_write(TX_DATA, b * BLK + o + n, (unsigned char *)blkTmp, t);
            }
            vm_write(TX_DATA, b * BLK + o, (unsigned char *)s, n);
            int k = nl_count(s, n);
            SET_BLEN(b, len + n);
            SET_BNL(b, BNL(b) + k);
            docCN[d] = len + n;
            docLen[d] += n;
            docNl[d] += k;
            return;
        }
        if (o < len) {
            /* split: the rest of the block goes to a new block after it */
            int t = len - o;
            vm_read(TX_DATA, b * BLK + o, (unsigned char *)blkTmp, t);
            int tl = nl_count(blkTmp, t);
            int nb = blk_alloc();
            doc_link_after(d, b, nb);
            vm_write(TX_DATA, nb * BLK, (unsigned char *)blkTmp, t);
            SET_BLEN(nb, t);
            SET_BNL(nb, tl);
            SET_BLEN(b, o);
            SET_BNL(b, BNL(b) - tl);
            docCN[d] = o;
        }
        int room = BLK - o;
        if (room == 0) {
            /* full: continue in a new block after it */
            int nb2 = blk_alloc();
            doc_link_after(d, b, nb2);
            docCS[d] += o;
            docCL[d] += BNL(b);
            docCB[d] = nb2;
            docCN[d] = 0;
            continue;
        }
        int k2 = n < room ? n : room;
        vm_write(TX_DATA, b * BLK + o, (unsigned char *)s, k2);
        int kl = nl_count(s, k2);
        SET_BLEN(b, o + k2);
        SET_BNL(b, BNL(b) + kl);
        docCN[d] = o + k2;
        docLen[d] += k2;
        docNl[d] += kl;
        s = s + k2;
        n -= k2;
        p += k2;
    }
}

void doc_delete(int d, int p, int n)
{
    while (n > 0) {
        doc_locate(d, p);
        int b = docCB[d];
        int o = p - docCS[d];
        int len = docCN[d];
        if (o >= len) return;
        int k = len - o;
        if (k > n) k = n;
        vm_read(TX_DATA, b * BLK + o, (unsigned char *)blkTmp, k);
        int kl = nl_count(blkTmp, k);
        int t = len - o - k;
        if (t > 0) {
            vm_read(TX_DATA, b * BLK + o + k, (unsigned char *)blkTmp, t);
            vm_write(TX_DATA, b * BLK + o, (unsigned char *)blkTmp, t);
        }
        SET_BLEN(b, len - k);
        SET_BNL(b, BNL(b) - kl);
        docLen[d] -= k;
        docNl[d] -= kl;
        docCN[d] = len - k;
        n -= k;
        if (len - k == 0 && (BPREV(b) >= 0 || BNEXT(b) >= 0)) {
            doc_unlink(d, b);
            doc_cache_head(d);
            continue;
        }
        /* merge with the next block when both fit in one */
        int nx = BNEXT(b);
        if (nx >= 0 && len - k + BLEN(nx) <= BLK) {
            int m = BLEN(nx);
            vm_read(TX_DATA, nx * BLK, (unsigned char *)blkTmp, m);
            vm_write(TX_DATA, b * BLK + len - k, (unsigned char *)blkTmp, m);
            SET_BLEN(b, len - k + m);
            SET_BNL(b, BNL(b) + BNL(nx));
            doc_unlink(d, nx);
            docCN[d] = len - k + m;
        }
    }
}

/* the line holding offset p */
int doc_line_of(int d, int p)
{
    doc_locate(d, p);
    int o = p - docCS[d];
    vm_read(TX_DATA, docCB[d] * BLK, (unsigned char *)scanBuf, o);
    return docCL[d] + nl_count(scanBuf, o);
}

/* the offset where a line starts (the last line if there are fewer) */
int doc_line_pos(int d, int line)
{
    if (line <= 0) return 0;
    if (line > docNl[d]) line = docNl[d];
    if (line <= 0) return 0;
    int b = docCB[d];
    int s = docCS[d];
    int l = docCL[d];
    if (l >= line) { b = docHead[d]; s = 0; l = 0; }
    /* the block holding the line-th newline */
    while (l + BNL(b) < line && BNEXT(b) >= 0) { s += BLEN(b); l += BNL(b); b = BNEXT(b); }
    docCB[d] = b;
    docCS[d] = s;
    docCL[d] = l;
    docCN[d] = BLEN(b);
    int need = line - l;
    int n = BLEN(b);
    vm_read(TX_DATA, b * BLK, (unsigned char *)scanBuf, n);
    int i;
    for (i = 0; i < n; i++) {
        if (scanBuf[i] == '\n') {
            need--;
            if (need == 0) return s + i + 1;
        }
    }
    return docLen[d];
}

/* copies n bytes of text sd at sp to text dd at dp (ranges must not overlap
 * inside one text, and dp must not be before sp + n there) */
void doc_copy(int dd, int dp, int sd, int sp, int n)
{
    while (n > 0) {
        int k = n > 4096 ? 4096 : n;
        doc_read(sd, sp, copyBuf, k);
        doc_insert(dd, dp, copyBuf, k);
        sp += k;
        dp += k;
        n -= k;
    }
}

#include "ide_tree.h"

/* ---- the edited text ---- */
/* Line starts where the block comment state is known, ascending, so drawing
 * never scans far: one is added every cmtGap bytes of a scan, and when the
 * table is full every other one is dropped and the gap doubles. */
#define CMT_MAX 64
int cmtPos[CMT_MAX];
int cmtState[CMT_MAX];
int cmtCount;
int cmtGap = 16384;

/* forgets what an edit at p may have changed */
void cmt_forget(int p)
{
    while (cmtCount > 0 && cmtPos[cmtCount - 1] > p) cmtCount--;
}

void cmt_add(int p, int state)
{
    if (cmtCount > 0 && cmtPos[cmtCount - 1] >= p) return;
    if (cmtCount == CMT_MAX) {
        int i;
        for (i = 0; i < CMT_MAX / 2; i++) { cmtPos[i] = cmtPos[2 * i + 1]; cmtState[i] = cmtState[2 * i + 1]; }
        cmtCount = CMT_MAX / 2;
        cmtGap = cmtGap * 2;
    }
    cmtPos[cmtCount] = p;
    cmtState[cmtCount] = state;
    cmtCount++;
}

int ed_len() { return docLen[DOC_TEXT]; }
int ed_lines() { return docNl[DOC_TEXT] + 1; }

int ed_at(int i)
{
    if (i >= docCS[0] && i < docCS[0] + docCN[0])
        return (int)vm_r8(TX_DATA, docCB[0] * BLK + i - docCS[0]);
    return doc_at(DOC_TEXT, i);
}

void ed_changed(int p)
{
    edModified = 1;
    edPinned = 1;
    builtOk = 0;
    cmt_forget(p);
}

void ed_insert(int p, char *s, int n)
{
    if (n <= 0) return;
    doc_insert(DOC_TEXT, p, s, n);
    ed_changed(p);
}

void ed_delete(int p, int n)
{
    if (n <= 0) return;
    doc_delete(DOC_TEXT, p, n);
    ed_changed(p);
}

void sel_clear()
{
    selAnchor = -1;
    selBlock = 0;
}

void ed_clear()
{
    doc_clear(DOC_TEXT);
    edCur = 0;
    edCurLine = 0;
    edTop = 0;
    edTopLine = 0;
    edLeft = 0;
    edWantCol = 0;
    edModified = 0;
    cmtCount = 0;
    cmtGap = 16384;
    followCursor = 1;
    dragMode = DRAG_NONE;
    sel_clear();
}

/* ---- lines and columns ---- */
int line_start(int p)
{
    while (p > 0 && ed_at(p - 1) != '\n') p--;
    return p;
}

int line_end(int p)
{
    int n = ed_len();
    while (p < n && ed_at(p) != '\n') p++;
    return p;
}

/* start of the next line, or -1 at the last line */
int next_line(int p)
{
    int e = line_end(p);
    if (e >= ed_len()) return -1;
    return e + 1;
}

/* start of the previous line, or -1 at the first line */
int prev_line(int p)
{
    int s = line_start(p);
    if (s == 0) return -1;
    return line_start(s - 1);
}

int col_of(int p)
{
    int i = line_start(p);
    int c = 0;
    while (i < p) {
        if (ed_at(i) == '\t') c = (c / TAB_WIDTH + 1) * TAB_WIDTH;
        else c++;
        i++;
    }
    return c;
}

/* offset in the line starting at ls closest to visual column col */
int pos_at_col(int ls, int col)
{
    int n = ed_len();
    int i = ls;
    int c = 0;
    while (i < n) {
        int ch = ed_at(i);
        if (ch == '\n') break;
        int w = ch == '\t' ? (c / TAB_WIDTH + 1) * TAB_WIDTH - c : 1;
        if (c + w > col) break;
        c += w;
        i++;
    }
    return i;
}

/* visual width of the line starting at ls */
int line_width(int ls)
{
    return col_of(line_end(ls));
}

int line_of(int p) { return doc_line_of(DOC_TEXT, p); }
int line_pos(int line) { return doc_line_pos(DOC_TEXT, line); }

/* Moves the cursor to an offset (line number recomputed if not given). */
void set_cursor(int p, int line)
{
    if (p < 0) p = 0;
    if (p > ed_len()) p = ed_len();
    edCur = p;
    edCurLine = line >= 0 ? line : line_of(p);
}

void keep_cursor_visible()
{
    if (edCurLine < edTopLine) {
        edTop = line_start(edCur);
        edTopLine = edCurLine;
    }
    if (edCurLine >= edTopLine + ED_ROWS) {
        if (edCurLine - (edTopLine + ED_ROWS) < ED_ROWS) {
            while (edCurLine >= edTopLine + ED_ROWS) {
                int q = next_line(edTop);
                if (q < 0) break;
                edTop = q;
                edTopLine++;
            }
        } else {
            edTopLine = edCurLine - ED_ROWS + 1;
            edTop = line_pos(edTopLine);
        }
    }
    int c = col_of(edCur);
    if (c < edLeft) edLeft = c;
    if (c >= edLeft + edCols) edLeft = c - edCols + 1;
}

/* Shows lines from `line` on, without moving the cursor. */
void scroll_to_line(int line)
{
    int maxTop = ed_lines() - ED_ROWS;
    if (line > maxTop) line = maxTop;
    if (line < 0) line = 0;
    edTopLine = line;
    edTop = line_pos(line);
    followCursor = 0;
}

/* ---- syntax colors ---- */
int is_word_char(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

char kwList[] = " auto break case char const continue default do double else enum extern float for goto if inline int long register return short signed sizeof static struct switch typedef union unsigned void volatile while bool _Bool true false NULL ";

int is_keyword(char *w, int n)
{
    int i = 0;
    while (kwList[i]) {
        if (kwList[i] == ' ' && kwList[i + 1]) {
            int k = 0;
            while (k < n && kwList[i + 1 + k] == w[k]) k++;
            if (k == n && kwList[i + 1 + n] == ' ') return 1;
        }
        i++;
    }
    return 0;
}

/* Is a block comment open at line start p? Scans from the nearest known
 * line start before p, a block at a time, leaving new known points along
 * the way (only past the last known point, so the table stays ascending). */
char cmtSpecial[256];             /* the characters the scan below must look at */

int comment_state_at(int p)
{
    if (!cmtSpecial['/']) {
        cmtSpecial[10] = 1;          /* newline */
        cmtSpecial['/'] = 1;
        cmtSpecial['*'] = 1;
        cmtSpecial['"'] = 1;
        cmtSpecial[39] = 1;          /* quote */
        cmtSpecial[92] = 1;          /* backslash */
    }
    int i = 0;
    int inC = 0;
    int k = cmtCount - 1;
    while (k >= 0 && cmtPos[k] > p) k--;
    if (k >= 0) { i = cmtPos[k]; inC = cmtState[k]; }
    int tail = k == cmtCount - 1;
    int last = i;
    int inS = 0;
    int lineCmt = 0;
    int skip = 0;                /* the character after a backslash in a string */
    int half = 0;                /* '/' in code, or '*' in a comment, waiting for its pair */
    while (i < p) {
        int n = p - i;
        if (n > BLK) n = BLK;
        doc_read(DOC_TEXT, i, scanBuf, n);
        int j;
        for (j = 0; j < n; j++) {
            /* a run of other characters changes nothing */
            if (!skip && !half) {
                while (j < n && !cmtSpecial[scanBuf[j] & 255]) j++;
                if (j == n) break;
            }
            int c = scanBuf[j];
            if (skip) { skip = 0; continue; }
            if (c == '\n') {
                lineCmt = 0;
                inS = 0;
                half = 0;
                int ls = i + j + 1;
                if (tail && ls - last >= cmtGap && ls < p) { cmt_add(ls, inC); last = ls; }
                continue;
            }
            if (lineCmt) continue;
            if (inC) {
                if (half && c == '/') { inC = 0; half = 0; continue; }
                half = c == '*';
                continue;
            }
            if (inS) {
                if (c == '\\') skip = 1;
                else if (c == inS) inS = 0;
                continue;
            }
            if (half) {
                half = 0;
                if (c == '*') { inC = 1; continue; }
                if (c == '/') { lineCmt = 1; continue; }
            }
            if (c == '/') half = 1;
            else if (c == '"' || c == '\'') inS = c;
        }
        i += n;
    }
    if (tail) cmt_add(p, inC);
    return inC;
}

/* ---- selection ---- */
int has_selection()
{
    return selBlock || (selAnchor >= 0 && selAnchor != edCur);
}

/* the selected range of text (not for block selections) */
int sel_start() { return selAnchor < edCur ? selAnchor : edCur; }
int sel_end() { return selAnchor < edCur ? edCur : selAnchor; }

/* block selection bounds */
int blk_l0() { return selALine < selCLine ? selALine : selCLine; }
int blk_l1() { return selALine < selCLine ? selCLine : selALine; }
int blk_c0() { return selACol < selCCol ? selACol : selCCol; }
int blk_c1() { return selACol < selCCol ? selCCol : selACol; }

/* ---- drawing ---- */
void draw_bar(int row, char *text)
{
    int col = 0;
    int attr = A_BAR;
    int i = 0;
    if (row == ROW_STATUS) barItems = 0;
    while (text[i] && col < CON_COLS) {
        /* ~ toggles the key highlight; on the status bar "~key~ Label" is clickable */
        if (text[i] == '~') {
            attr = attr == A_BAR ? A_BAR_KEY : A_BAR;
            if (row == ROW_STATUS && attr == A_BAR_KEY && barItems < 10) {
                int n = 0;
                int j = i + 2;
                int key = 0;
                while (text[j] >= '0' && text[j] <= '9') { n = n * 10 + (text[j] - '0'); j++; }
                if (n) key = CON_KEY_F1 + n - 1;
                else if (text[i + 1] == 'E') key = text[i + 2] == 's' ? 27 : '\n';      /* Esc, Enter */
                else if (text[i + 1] == 'B') key = 8;                                   /* Backspace */
                if (barItems > 0) barItemCol1[barItems - 1] = col - 1;
                barItemCol0[barItems] = col;
                barItemCol1[barItems] = CON_COLS - 1;
                barItemKey[barItems] = key;
                barItems++;
            }
            i++;
            continue;
        }
        con_set(col++, row, text[i++], attr);
    }
    con_fill(col, row, ' ', A_BAR);
}

/* the key of the status bar label at a column, or 0 */
int bar_key_at(int col)
{
    int i;
    for (i = 0; i < barItems; i++)
        if (col >= barItemCol0[i] && col <= barItemCol1[i]) return barItemKey[i];
    return 0;
}

void draw_tabs();
void draw_panel();

/* line drawing state */
int dlRow;
int dlLine;
int dlCol;
int dlVc;
int dlSel0;
int dlSel1;
int dlBlockRow;                  /* this line is in a block selection */
int dlC0;
int dlC1;

/* puts the character at offset pos on screen (tabs expanded, scrolled) */
void dl_put(int pos, int ch, int attr)
{
    if (dlCol >= CON_COLS) return;
    int w = 1;
    if (ch == '\t') { w = (dlVc / TAB_WIDTH + 1) * TAB_WIDTH - dlVc; ch = ' '; }
    if (pos >= dlSel0 && pos < dlSel1) attr = A_SEL;
    while (w > 0) {
        if (dlVc >= edLeft && dlCol < CON_COLS) {
            int a = attr;
            if (dlBlockRow && dlVc >= dlC0 && dlVc < dlC1) a = A_SEL;
            con_set(dlCol++, dlRow, ch, a);
        }
        dlVc++;
        w--;
    }
}

/* Draws the line starting at ls with syntax colors; returns the block
 * comment state at its end. dlNext gets the next line's start or -1. */
int dlNext;

int draw_line(int ls, int inC)
{
    int n = ed_len();
    int i = ls;
    while (i < n && (ed_at(i) == ' ' || ed_at(i) == '\t')) i++;
    int pre = i < n && ed_at(i) == '#' && !inC;
    i = ls;
    while (i < n) {
        int c = ed_at(i);
        if (c == '\n') break;
        int c1 = i + 1 < n ? ed_at(i + 1) : 0;
        if (inC) {
            if (c == '*' && c1 == '/') { dl_put(i, c, A_COMMENT); dl_put(i + 1, c1, A_COMMENT); i += 2; inC = 0; continue; }
            dl_put(i, c, A_COMMENT);
            i++;
            continue;
        }
        if (c == '/' && c1 == '/') {
            while (i < n && ed_at(i) != '\n') { dl_put(i, ed_at(i), A_COMMENT); i++; }
            break;
        }
        if (c == '/' && c1 == '*') {
            dl_put(i, c, A_COMMENT);
            dl_put(i + 1, c1, A_COMMENT);
            i += 2;
            inC = 1;
            continue;
        }
        if (c == '"' || c == '\'') {
            dl_put(i, c, A_STRING);
            i++;
            while (i < n) {
                int s = ed_at(i);
                if (s == c || s == '\n') break;
                if (s == '\\' && i + 1 < n && ed_at(i + 1) != '\n') { dl_put(i, s, A_STRING); i++; s = ed_at(i); }
                dl_put(i, s, A_STRING);
                i++;
            }
            if (i < n && ed_at(i) == c) { dl_put(i, c, A_STRING); i++; }
            continue;
        }
        if (pre) { dl_put(i, c, A_PREPROC); i++; continue; }
        if (c >= '0' && c <= '9' && (i == ls || !is_word_char(ed_at(i - 1)))) {
            while (i < n) {
                int d = ed_at(i);
                if (!is_word_char(d) && d != '.') break;
                dl_put(i, d, A_NUMBER);
                i++;
            }
            continue;
        }
        if (is_word_char(c)) {
            char w[16];
            int s0 = i;
            while (i < n && is_word_char(ed_at(i))) { if (i - s0 < 16) w[i - s0] = (char)ed_at(i); i++; }
            int a = i - s0 < 16 && is_keyword(w, i - s0) ? A_KEYWORD : A_TEXT;
            int k;
            for (k = s0; k < i; k++) dl_put(k, ed_at(k), a);
            continue;
        }
        dl_put(i, c, A_TEXT);
        i++;
    }
    /* a selected line end shows as one selected cell */
    if (i < n && i >= dlSel0 && i < dlSel1 && dlVc >= edLeft && dlCol < CON_COLS) { con_set(dlCol++, dlRow, ' ', A_SEL); dlVc++; }
    while (dlCol < CON_COLS) {
        int v = edLeft + dlCol - ED_GUTTER - edX;
        con_set(dlCol, dlRow, ' ', dlBlockRow && v >= dlC0 && v < dlC1 ? A_SEL : A_TEXT);
        dlCol++;
    }
    dlNext = i < n ? i + 1 : -1;
    return inC;
}

void draw_screen()
{
    char t[CON_COLS + 33];
    draw_tabs();
    draw_panel();
    int errHere = errLine >= 0 && edStorage == errStorage && path_eq(errPath, edPath) ? errLine : -1;
    /* selection */
    dlSel0 = 0;
    dlSel1 = 0;
    if (!selBlock && selAnchor >= 0) { dlSel0 = sel_start(); dlSel1 = sel_end(); }
    /* text */
    int inC = comment_state_at(edTop);
    int p = edTop;
    int r;
    for (r = 0; r < ED_ROWS; r++) {
        int row = ED_TOP + r;
        int line = edTopLine + r;
        if (p < 0) {
            con_fill(edX, row, ' ', A_TEXT);
            con_set(edX, row, '~', A_GUTTER);
            continue;
        }
        /* gutter */
        char num[12];
        int ga = line == errHere ? A_GUTTER_ERR : (line == edCurLine ? A_GUTTER_CUR : A_GUTTER);
        str_utoa((unsigned)(line + 1), num);
        int nl = str_len(num);
        int k;
        for (k = 0; k < ED_GUTTER - 1; k++) {
            int idx = k - (ED_GUTTER - 1 - nl);
            con_set(edX + k, row, idx >= 0 && idx < nl ? num[idx] : ' ', ga);
        }
        con_set(edX + ED_GUTTER - 1, row, ' ', A_TEXT);
        dlRow = row;
        dlLine = line;
        dlCol = edX + ED_GUTTER;
        dlVc = 0;
        dlBlockRow = selBlock && line >= blk_l0() && line <= blk_l1();
        dlC0 = blk_c0();
        dlC1 = blk_c1();
        inC = draw_line(p, inC);
        p = dlNext;
    }
    /* message line */
    con_write(0, ROW_MSG, msgText, msgAttr);
    con_fill(str_len(msgText) < CON_COLS ? str_len(msgText) : CON_COLS, ROW_MSG, ' ', msgAttr);
    /* status line */
    str_copy(t, " Ln ", CON_COLS + 33);
    str_cat_int(t, edCurLine + 1, CON_COLS + 33);
    str_cat(t, "/", CON_COLS + 33);
    str_cat_int(t, ed_lines(), CON_COLS + 33);
    str_cat(t, " Col ", CON_COLS + 33);
    str_cat_int(t, col_of(edCur) + 1, CON_COLS + 33);
    while (str_len(t) < 22) str_cat(t, " ", CON_COLS + 33);
    str_cat(t, "~F1~ Help ~F2~ Save ~F3~ Open ~F4~ Files ~F5~ Run ~F7~ Build ~F10~ Quit", CON_COLS + 33);
    draw_bar(ROW_STATUS, t);
    /* cursor (hidden while the view is scrolled away from it, or in the panel) */
    int cc = col_of(edCur) - edLeft + ED_GUTTER + edX;
    int cr = edCurLine - edTopLine;
    if (!pnFocus && cr >= 0 && cr < ED_ROWS && cc >= ED_GUTTER + edX && cc < CON_COLS) {
        con_goto(cc, ED_TOP + cr);
        con_show_cursor(1);
    } else con_show_cursor(0);
}

/* ---- prompts ---- */
/* Asks for a line of text on the message row. Returns 0 on Escape. */
int prompt(char *label, char *buf, int cap)
{
    int n = str_len(buf);
    for (;;) {
        int col = con_write(0, ROW_MSG, label, A_PROMPT);
        int start = col;
        int i;
        for (i = 0; i < n && col < CON_COLS; i++) con_set(col++, ROW_MSG, buf[i], A_PROMPT);
        con_fill(col, ROW_MSG, ' ', A_PROMPT);
        con_goto(start + n < CON_COLS ? start + n : CON_COLS - 1, ROW_MSG);
        con_show_cursor(1);
        int k = con_getkey();
        if (k == 27) { set_msg("", A_MSG); return 0; }
        if (k == '\n') { buf[n] = 0; set_msg("", A_MSG); return 1; }
        if (k == 8) { if (n > 0) n--; buf[n] = 0; continue; }
        if (k >= 32 && k < 127 && n < cap - 1) { buf[n++] = (char)k; buf[n] = 0; }
    }
    return 0;
}

/* y / n / Escape question; returns 1, 0 or -1 */
int ask_yes_no(char *question)
{
    con_write(0, ROW_MSG, question, A_PROMPT);
    con_fill(str_len(question), ROW_MSG, ' ', A_PROMPT);
    for (;;) {
        int k = con_getkey();
        if (k == 'y' || k == 'Y') return 1;
        if (k == 'n' || k == 'N') return 0;
        if (k == 27) return -1;
    }
    return -1;
}

/* ---- files ---- */
/* <IDE folder>/name */
void ide_file(char *name, char *out)
{
    str_copy(out, ideDir, PATH_MAX);
    str_cat(out, "/", PATH_MAX);
    str_cat(out, name, PATH_MAX);
}

/* Splits "sd:/a/b.c" or "flash:/x" or "/x" into a path and a storage. */
void parse_path(char *in, char *path, unsigned *storage)
{
    *storage = ideStorage;
    if (in[0] == 's' && in[1] == 'd' && in[2] == ':') { *storage = 1; in += 3; }
    else if (in[0] == 'f' && in[1] == 'l' && in[2] == 'a' && in[3] == 's' && in[4] == 'h' && in[5] == ':') { *storage = 0; in += 6; }
    path[0] = 0;
    if (in[0] != '/') str_copy(path, "/", PATH_MAX);
    str_cat(path, in, PATH_MAX);
}

/* "sd:" or "flash:" followed by the path */
void job_path(char *out, char *path, unsigned storage, int cap)
{
    str_copy(out, storage == 1 ? "sd:" : "flash:", cap);
    str_cat(out, path, cap);
}

/* What a path is: 1 a text file, 0 nothing, -1 unreadable, -2 a file with
 * zero bytes in its first 4 KB (not text), -3 a folder. */
int probe_file(char *path, unsigned storage)
{
    unsigned size = 0;
    unsigned len = 0;
    unsigned type = 0;
    int i;
    int r = narm_file_size(path, storage, &size);
    if (r < 0 || size == 0) {
        /* a folder can look like an empty file */
        char name[8];
        if (path[1] == 0 || narm_dir_entry(path, 0, name, 8, &len, &type, storage) > 0) return -3;
        if (r == -3) return narm_file_exists(path, storage) ? -3 : 0;
        return r < 0 ? -1 : 1;
    }
    int got = narm_file_read(path, ioBuf, 0, size > 4096u ? 4096u : size, storage);
    if (got <= 0) return -1;
    for (i = 0; i < got; i++) if (!ioBuf[i]) return -2;
    return 1;
}

/* Reads a file into the editor, a chunk at a time (any size). Returns 0 if
 * it does not exist, -1 on a read error, -2 if it is not text, 1 when loaded. */
int load_file2(char *path, unsigned storage)
{
    unsigned size = 0;
    int r = probe_file(path, storage);
    if (r != 1) return r == -3 ? -1 : r;
    if (narm_file_size(path, storage, &size) < 0) return 0;
    ed_clear();
    unsigned done = 0;
    while (done < size) {
        unsigned chunk = size - done;
        if (chunk > 4096u) chunk = 4096u;
        int got = narm_file_read(path, ioBuf, done, chunk, storage);
        if (got <= 0) { ed_clear(); return -1; }
        /* drop carriage returns */
        int w = 0;
        int i;
        for (i = 0; i < got; i++) if (ioBuf[i] != '\r') ioBuf[w++] = ioBuf[i];
        doc_insert(DOC_TEXT, ed_len(), ioBuf, w);
        done += (unsigned)got;
    }
    set_cursor(0, 0);
    edModified = 0;
    return 1;
}

/* Writes the text in the chain from block b to path; returns the byte count
 * or -1. */
int write_text(char *path, unsigned storage, int b)
{
    narm_file_delete(path, storage);
    if (!narm_file_create(path, storage)) return -1;
    unsigned off = 0;
    while (b >= 0) {
        int n = BLEN(b);
        if (n > 0) {
            vm_read(TX_DATA, b * BLK, (unsigned char *)ioBuf, n);
            if (narm_file_write(path, ioBuf, off, (unsigned)n, storage) != n) return -1;
            off += (unsigned)n;
        }
        b = BNEXT(b);
    }
    return (int)off;
}

/* Saves a chain of blocks to path: to <path>.sav first, then renamed over the
 * file, so a failed write never destroys the saved copy. Returns the byte
 * count, or -1 with a message. */
int save_text(char *path, unsigned storage, int head)
{
    char tmp[PATH_MAX + 8];
    char e[CON_COLS + 1];
    int bytes;
    str_copy(tmp, path, PATH_MAX + 8);
    str_cat(tmp, ".sav", PATH_MAX + 8);
    if (str_len(path) + 4 < PATH_MAX) {
        bytes = write_text(tmp, storage, head);
        if (bytes >= 0) {
            narm_file_delete(path, storage);
            if (narm_file_rename(tmp, path, storage)) return bytes;
            str_copy(e, "Saved as ", CON_COLS + 1);
            str_cat(e, tmp, CON_COLS + 1);
            str_cat(e, " (cannot rename it).", CON_COLS + 1);
            set_msg(e, A_MSG_ERR);
            return -1;
        }
        narm_file_delete(tmp, storage);
    } else {
        bytes = write_text(path, storage, head);
        if (bytes >= 0) return bytes;
    }
    str_copy(e, "Write error: not saved: ", CON_COLS + 1);
    str_cat(e, path, CON_COLS + 1);
    set_msg(e, A_MSG_ERR);
    return -1;
}

#include "ide_tabs.h"

void save_session();

int save_file()
{
    char path[PATH_MAX];
    char m[CON_COLS + 1];
    unsigned st = edStorage;
    int named = 0;
    str_copy(path, edPath, PATH_MAX);
    if (!path[0]) {
        /* offer the folder selected in the panel */
        char name[PATH_MAX];
        str_copy(name, "/", PATH_MAX);
        if (trCount[TR_PANEL]) {
            int i = trSel[TR_PANEL];
            if (!(TR_FLAGS(TR_PANEL, i) & TR_DIR)) i = tree_parent(TR_PANEL, i);
            if (tree_path(TR_PANEL, i, path)) {
                job_path(name, path, trStorage[TR_PANEL], PATH_MAX);
                if (path[1]) str_cat(name, "/", PATH_MAX);
            }
        }
        if (!prompt("Save as: ", name, PATH_MAX)) return 0;
        parse_path(name, path, &st);
        if (tab_find(path, st) >= 0) { set_msg("That file is open in another tab.", A_MSG_ERR); return 0; }
        if (probe_file(path, st) == -3) { set_msg("That is a folder. Not saved.", A_MSG_ERR); return 0; }
        named = 1;
    }
    int bytes = save_text(path, st, docHead[DOC_TEXT]);
    if (bytes < 0) return 0;
    str_copy(edPath, path, PATH_MAX);
    edStorage = st;
    edModified = 0;
    edPinned = 1;
    tree_note_file(TR_PANEL, edPath, edStorage);
    if (named) save_session();
    str_copy(m, "Saved ", CON_COLS + 1);
    str_cat(m, edPath, CON_COLS + 1);
    str_cat(m, " (", CON_COLS + 1);
    str_cat_int(m, bytes, CON_COLS + 1);
    str_cat(m, " bytes).", CON_COLS + 1);
    set_msg(m, A_MSG);
    return 1;
}

/* ---- the session ----
 * <IDE folder>/last.txt: the file in the editor (may be empty), then
 *   folder PATH       the panel's folder
 *   panel WIDTH 0|1   its width, and whether it is shown
 *   tab PATH          each other file that is open to stay
 */
int sesPos;

void session_put(char *file, char *line)
{
    char t[PATH_MAX + 24];
    str_copy(t, line, PATH_MAX + 24);
    str_cat(t, "\n", PATH_MAX + 24);
    int n = str_len(t);
    narm_file_write(file, t, (unsigned)sesPos, (unsigned)n, ideStorage);
    sesPos += n;
}

void save_session()
{
    char file[PATH_MAX];
    char p[PATH_MAX];
    char spec[PATH_MAX + 8];
    char line[PATH_MAX + 24];
    int i;
    ide_file("last.txt", file);
    narm_file_delete(file, ideStorage);
    if (!narm_file_create(file, ideStorage)) return;
    sesPos = 0;
    line[0] = 0;
    if (edPath[0]) job_path(line, edPath, edStorage, PATH_MAX + 24);
    session_put(file, line);
    if (trCount[TR_PANEL]) {
        tree_name(TR_PANEL, 0, p, PATH_MAX);
        job_path(spec, p, trStorage[TR_PANEL], PATH_MAX + 8);
        str_copy(line, "folder ", PATH_MAX + 24);
        str_cat(line, spec, PATH_MAX + 24);
        session_put(file, line);
    }
    str_copy(line, "panel ", PATH_MAX + 24);
    str_cat_int(line, pnWidth, PATH_MAX + 24);
    str_cat(line, pnShown ? " 1" : " 0", PATH_MAX + 24);
    session_put(file, line);
    for (i = 0; i < tabCount; i++) {
        tab_path(i, p);
        if (!p[0] || (i != tabCur && !TABW(i, TB_PINNED))) continue;
        job_path(spec, p, tab_storage(i), PATH_MAX + 8);
        str_copy(line, "tab ", PATH_MAX + 24);
        str_cat(line, spec, PATH_MAX + 24);
        session_put(file, line);
    }
}

/* Reads the next line of the session file; 0 at its end. */
int session_line(char *file, char *out, int cap)
{
    int got = narm_file_read(file, out, (unsigned)sesPos, (unsigned)(cap - 1), ideStorage);
    int n = 0;
    if (got <= 0) return 0;
    out[got] = 0;
    while (out[n] && out[n] != '\n') n++;
    sesPos += n + 1;
    while (n > 0 && (out[n - 1] == '\r' || out[n - 1] == ' ')) n--;
    out[n] = 0;
    return 1;
}

/* the rest of s after a word and a space, or 0 */
char *after_word(char *s, char *word)
{
    int i = 0;
    while (word[i] && s[i] == word[i]) i++;
    if (word[i] || s[i] != ' ') return 0;
    return s + i + 1;
}

/* Returns 0 if the user cancelled. */
int confirm_discard()
{
    char q[CON_COLS + 1];
    if (!edModified) return 1;
    str_copy(q, "Save changes to ", CON_COLS + 1);
    str_cat(q, edPath[0] ? base_name(edPath) : "untitled.c", 46);
    str_cat(q, " first? (y/n, Esc cancels)", CON_COLS + 1);
    int a = ask_yes_no(q);
    if (a < 0) { set_msg("", A_MSG); return 0; }
    if (a == 1) return save_file();
    return 1;
}

/* Before quitting: asks about every tab with changes. */
int confirm_quit()
{
    int i;
    for (i = 0; i < tabCount; i++) {
        if (!tab_modified(i)) continue;
        tab_go(i);
        keep_cursor_visible();
        draw_screen();
        if (!confirm_discard()) return 0;
    }
    return 1;
}

void open_folder(char *path, unsigned storage);

/* Shows a file: its tab if it is open, else a new one. `pin`: it keeps its
 * tab. A folder opens in the panel. Returns 1 if a file is shown. */
int open_path(char *spec, int pin)
{
    char path[PATH_MAX];
    char m[CON_COLS + 1];
    unsigned st;
    parse_path(spec, path, &st);
    int n = str_len(path);
    if (n > 1 && path[n - 1] == '/') path[n - 1] = 0;
    int i = tab_find(path, st);
    if (i >= 0) {
        tab_go(i);
        if (pin) edPinned = 1;
        return 1;
    }
    int r = probe_file(path, st);
    if (r == -3) { open_folder(path, st); return 0; }
    job_path(m, path, st, CON_COLS + 1);
    if (r < 0) {
        str_cat(m, r == -2 ? " is not a text file." : ": read error.", CON_COLS + 1);
        set_msg(m, A_MSG_ERR);
        return 0;
    }
    tab_new();
    ed_clear();
    edPath[0] = 0;
    edStorage = st;
    if (r == 1) r = load_file2(path, st);
    if (r < 0) {
        /* an untitled tab, so that saving cannot wipe the file */
        str_cat(m, ": read error.", CON_COLS + 1);
        set_msg(m, A_MSG_ERR);
        return 0;
    }
    if (r == 0) str_cat(m, ": new file.", CON_COLS + 1);
    set_msg(m, A_MSG);
    str_copy(edPath, path, PATH_MAX);
    edPinned = pin || r == 0;
    builtOk = 0;
    save_session();
    return 1;
}

void open_prompt()
{
    char name[PATH_MAX];
    job_path(name, edPath, edStorage, PATH_MAX);
    if (!prompt("Open file or folder: ", name, PATH_MAX)) return;
    if (open_path(name, 1)) pnFocus = 0;
}

char templateText[] = "#include \"console.h\"\n\nint main()\n{\n    con_init();\n    con_puts(\"Hello, MPC-2350!\\n\");\n    con_getkey();\n    return 0;\n}\n";

void new_file()
{
    tab_new();
    ed_clear();
    edPath[0] = 0;
    ed_insert(0, templateText, str_len(templateText));
    edModified = 0;
    edPinned = 0;
    set_cursor(0, 0);
    set_msg("New program. F2 saves it.", A_MSG);
}

/* Closes the current tab. */
void close_tab()
{
    if (!confirm_discard()) return;
    tab_drop();
    if (tabCount == 0) new_file();
    save_session();
}

#include "ide_panel.h"

/* ---- build and run ---- */
void make_out_path()
{
    str_copy(ideOutPath, edPath, PATH_MAX - 6);
    int i = str_len(ideOutPath);
    while (i > 0 && ideOutPath[i - 1] != '.' && ideOutPath[i - 1] != '/') i--;
    if (i > 0 && ideOutPath[i - 1] == '.') ideOutPath[i - 1] = 0;
    str_cat(ideOutPath, ".narm", PATH_MAX);
}

char jobText[1024];                /* ncc_args.txt or ncc_result.txt */

void job_line(char *s)
{
    str_cat(jobText, s, 1024);
    str_cat(jobText, "\n", 1024);
}

/* Reads a small file into jobText; returns its length or -1. */
int read_job_file(char *name)
{
    char p[PATH_MAX];
    unsigned size = 0;
    ide_file(name, p);
    jobText[0] = 0;
    if (narm_file_size(p, ideStorage, &size) < 0) return -1;
    if (size > 1023u) size = 1023u;
    int got = narm_file_read(p, jobText, 0, size, ideStorage);
    if (got < 0) return -1;
    jobText[got] = 0;
    return got;
}

/* Finds "key value" in jobText and copies the value; 0 if missing. */
int job_field(char *key, char *out, int cap)
{
    int i = 0;
    int k = str_len(key);
    out[0] = 0;
    while (jobText[i]) {
        int j = 0;
        while (j < k && jobText[i + j] == key[j]) j++;
        if (j == k && jobText[i + k] == ' ') {
            i = i + k + 1;
            int n = 0;
            while (jobText[i] && jobText[i] != '\n' && n < cap - 1) out[n++] = jobText[i++];
            out[n] = 0;
            return 1;
        }
        while (jobText[i] && jobText[i] != '\n') i++;
        if (jobText[i]) i++;
    }
    return 0;
}

int job_number(char *key)
{
    char v[16];
    int n = 0;
    int i = 0;
    job_field(key, v, 16);
    while (v[i] >= '0' && v[i] <= '9') { n = n * 10 + (v[i] - '0'); i++; }
    return n;
}

/* Starts a program and waits until it has exited and the IDE has the screen
 * again. narm_spawn_program suspends the IDE until the child gives focus
 * back, which it does when it exits. Returns the child's PID or an error. */
int spawn_and_wait(char *path, unsigned storage)
{
    int pid = narm_spawn_program(path, storage);
    if (pid < 0) return pid;
    unsigned t0 = narm_millis();
    int lost = 0;
    for (;;) {
        int e = narm_poll_system_event();
        if (e == 2) lost = 1;
        if (e == 1) break;
        if (!narm_has_focus()) lost = 1;
        else if (lost) break;
        if (!lost && narm_millis() - t0 > 3000u) break;
        narm_sleep_ms(20);
    }
    con_invalidate();
    con_mouse_sync();
    dragMode = DRAG_NONE;
    return pid;
}

void set_msg_error_code(char *text, int code)
{
    char m[CON_COLS + 1];
    str_copy(m, text, CON_COLS + 1);
    str_cat(m, " (error ", CON_COLS + 1);
    str_cat_int(m, code, CON_COLS + 1);
    str_cat(m, ").", CON_COLS + 1);
    set_msg(m, A_MSG_ERR);
}

int build()
{
    if (edModified || !edPath[0]) { if (!save_file()) return 0; }
    if (!save_other_tabs()) return 0;
    edPinned = 1;
    make_out_path();
    char ncc[PATH_MAX];
    char p[PATH_MAX];
    char t[PATH_MAX + 16];
    unsigned size = 0;
    ide_file("ncc.narm", ncc);
    if (narm_file_size(ncc, ideStorage, &size) < 0) {
        str_copy(t, "The compiler is missing: ", PATH_MAX + 16);
        str_cat(t, ncc, PATH_MAX + 16);
        set_msg(t, A_MSG_ERR);
        return 0;
    }
    /* the job */
    jobText[0] = 0;
    str_utoa(edStorage, t);
    job_line(t);
    job_path(t, edPath, edStorage, PATH_MAX + 16);
    job_line(t);
    job_path(t, ideOutPath, edStorage, PATH_MAX + 16);
    job_line(t);
    str_copy(t, "-I ", PATH_MAX + 16);
    str_cat(t, ideStorage == 1 ? "sd:" : "flash:", PATH_MAX + 16);
    str_cat(t, ideDir, PATH_MAX + 16);
    str_cat(t, "/include", PATH_MAX + 16);
    job_line(t);
    job_line("--stack 16384");
    job_line("--heap 4096");
    ide_file("ncc_args.txt", p);
    narm_file_delete(p, ideStorage);
    if (!narm_file_create(p, ideStorage) ||
        narm_file_write(p, jobText, 0, (unsigned)str_len(jobText), ideStorage) != str_len(jobText)) {
        set_msg("Cannot write the compiler's job file.", A_MSG_ERR);
        return 0;
    }
    ide_file("ncc_result.txt", p);
    narm_file_delete(p, ideStorage);

    set_msg("Compiling...", A_MSG);
    draw_screen();
    con_present();
    unsigned t0 = narm_millis();
    int pid = spawn_and_wait(ncc, ideStorage);
    unsigned ms = narm_millis() - t0;
    builtOk = 0;
    if (pid < 0) { set_msg_error_code("Cannot start the compiler", pid); return 0; }
    if (read_job_file("ncc_result.txt") < 0) {
        set_msg("The compiler did not finish.", A_MSG_ERR);
        return 0;
    }
    char m[CON_COLS + 1];
    errLine = -1;
    if (job_number("ok")) {
        builtOk = 1;
        tree_note_file(TR_PANEL, ideOutPath, edStorage);
        str_copy(m, "Built ", CON_COLS + 1);
        str_cat(m, ideOutPath, CON_COLS + 1);
        str_cat(m, ": ", CON_COLS + 1);
        str_cat_int(m, job_number("image"), CON_COLS + 1);
        str_cat(m, " bytes, ", CON_COLS + 1);
        str_cat_int(m, (int)ms, CON_COLS + 1);
        str_cat(m, " ms.", CON_COLS + 1);
        int w = job_number("warnings");
        if (w) { str_cat(m, " Warnings: ", CON_COLS + 1); str_cat_int(m, w, CON_COLS + 1); }
        set_msg(m, A_MSG_OK);
        return 1;
    }
    char file[PATH_MAX];
    char err[CON_COLS + 1];
    int line = job_number("line");
    job_field("file", file, PATH_MAX);
    job_field("error", err, CON_COLS - 12);
    if (line > 0) {
        /* headers of the IDE's own include folder are on its drive */
        char inc[PATH_MAX];
        ide_file("include/", inc);
        int k = 0;
        while (inc[k] && inc[k] == file[k]) k++;
        errStorage = inc[k] ? edStorage : ideStorage;
        str_copy(errPath, file, PATH_MAX);
        errLine = line - 1;
        str_copy(errText, err, CON_COLS + 1);
    }
    if (line > 0 && str_eq(file, edPath)) {
        set_cursor(line_pos(errLine), -1);
        pnFocus = 0;
        sel_clear();
        followCursor = 1;
        edWantCol = 0;
        str_copy(m, "Line ", CON_COLS + 1);
        str_cat_int(m, line, CON_COLS + 1);
        str_cat(m, ": ", CON_COLS + 1);
    } else {
        /* in another file, or not tied to a line */
        m[0] = 0;
        if (file[0]) {
            if (line > 0) str_cat(m, "F8: ", CON_COLS + 1);
            str_cat(m, file, CON_COLS + 1);
            if (line > 0) { str_cat(m, ":", CON_COLS + 1); str_cat_int(m, line, CON_COLS + 1); }
            str_cat(m, ": ", CON_COLS + 1);
        }
    }
    str_cat(m, err[0] ? err : "build failed", CON_COLS + 1);
    set_msg(m, A_MSG_ERR);
    return 0;
}

/* F8: shows the line of the last build error, in whatever file it is. */
void goto_error()
{
    char spec[PATH_MAX + 8];
    char m[CON_COLS + 1];
    if (errLine < 0) { set_msg("The last build had no error.", A_MSG); return; }
    job_path(spec, errPath, errStorage, PATH_MAX + 8);
    if (!open_path(spec, 0)) return;
    pnFocus = 0;
    sel_clear();
    set_cursor(line_pos(errLine), -1);
    followCursor = 1;
    str_copy(m, "Line ", CON_COLS + 1);
    str_cat_int(m, errLine + 1, CON_COLS + 1);
    str_cat(m, ": ", CON_COLS + 1);
    str_cat(m, errText, CON_COLS + 1);
    set_msg(m, A_MSG_ERR);
}

void run_program()
{
    if (!builtOk && !build()) return;
    save_session();
    set_msg("Running...", A_MSG);
    draw_screen();
    con_present();
    int pid = spawn_and_wait(ideOutPath, edStorage);
    if (pid < 0) { set_msg_error_code("Cannot start the program", pid); return; }
    tree_refresh(TR_PANEL);            /* it may have written files */
    set_msg("Program finished.", A_MSG);
}

/* ---- clipboard ---- */
/* Copies the selection to the clipboard. */
void copy_selection()
{
    if (!has_selection()) return;
    doc_clear(DOC_CLIP);
    if (selBlock) {
        /* one piece per line, separated by newlines */
        int c0 = blk_c0();
        int c1 = blk_c1();
        int l = blk_l0();
        int l1 = blk_l1();
        int ls = line_pos(l);
        while (l <= l1) {
            int a = pos_at_col(ls, c0);
            int b = pos_at_col(ls, c1);
            if (b > a) doc_copy(DOC_CLIP, docLen[DOC_CLIP], DOC_TEXT, a, b - a);
            if (l < l1) doc_insert(DOC_CLIP, docLen[DOC_CLIP], "\n", 1);
            l++;
            ls = next_line(ls);
            if (ls < 0) break;
        }
        clipKind = CLIP_BLOCK;
    } else {
        int s0 = sel_start();
        doc_copy(DOC_CLIP, 0, DOC_TEXT, s0, sel_end() - s0);
        clipKind = CLIP_TEXT;
    }
}

/* Deletes the selection; the cursor goes to where it was. */
void delete_selection()
{
    if (!has_selection()) { sel_clear(); return; }
    if (selBlock) {
        int c0 = blk_c0();
        int c1 = blk_c1();
        int l0 = blk_l0();
        int l;
        for (l = blk_l1(); l >= l0; l--) {
            int ls = line_pos(l);
            int a = pos_at_col(ls, c0);
            int b = pos_at_col(ls, c1);
            ed_delete(a, b - a);
        }
        int top = line_pos(l0);
        set_cursor(pos_at_col(top, c0), l0);
    } else {
        int s0 = sel_start();
        int s1 = sel_end();
        ed_delete(s0, s1 - s0);
        set_cursor(s0, -1);
    }
    sel_clear();
}

/* Inserts clipboard bytes [from, from + n) at p. */
void paste_part(int p, int from, int n)
{
    doc_copy(DOC_TEXT, p, DOC_CLIP, from, n);
}

void paste()
{
    int n = docLen[DOC_CLIP];
    if (has_selection()) delete_selection();
    sel_clear();
    if (n == 0) return;
    if (clipKind == CLIP_LINES) {
        int ls = line_start(edCur);
        paste_part(ls, 0, n);
        set_cursor(ls + n, edCurLine + docNl[DOC_CLIP]);
        return;
    }
    if (clipKind == CLIP_BLOCK) {
        /* piece k goes to line cursor + k at the cursor's column */
        int col = col_of(edCur);
        int line = edCurLine;
        int from = 0;
        while (from <= n) {
            int e = from;
            while (e < n && doc_at(DOC_CLIP, e) != '\n') e++;
            if (line >= ed_lines()) ed_insert(ed_len(), "\n", 1);
            int ls = line_pos(line);
            int w = line_width(ls);
            int p;
            if (w < col) {
                /* pad a short line with spaces */
                p = line_end(ls);
                while (w < col) { ed_insert(p, " ", 1); p++; w++; }
            } else p = pos_at_col(ls, col);
            paste_part(p, from, e - from);
            if (e >= n) break;
            from = e + 1;
            line++;
        }
        set_cursor(pos_at_col(line_pos(edCurLine), col), edCurLine);
        return;
    }
    paste_part(edCur, 0, n);
    set_cursor(edCur + n, edCurLine + docNl[DOC_CLIP]);
}

void cut_line()
{
    int ls = line_start(edCur);
    int nl = next_line(edCur);
    int e = nl < 0 ? ed_len() : nl;
    sel_clear();
    if (!lastWasCut || clipKind != CLIP_LINES) doc_clear(DOC_CLIP);
    clipKind = CLIP_LINES;
    doc_copy(DOC_CLIP, docLen[DOC_CLIP], DOC_TEXT, ls, e - ls);
    if (nl < 0) doc_insert(DOC_CLIP, docLen[DOC_CLIP], "\n", 1);
    ed_delete(ls, e - ls);
    if (nl < 0 && ls > 0) { ed_delete(ls - 1, 1); ls = line_start(ls - 1); edCurLine--; }
    edCur = ls;
    if (edCur > ed_len()) edCur = ed_len();
}

/* ---- editing commands ---- */
void move_vert(int delta)
{
    int p = edCur;
    int line = edCurLine;
    while (delta < 0) { int q = prev_line(p); if (q < 0) break; p = q; line--; delta++; }
    while (delta > 0) { int q = next_line(p); if (q < 0) break; p = q; line++; delta--; }
    edCur = pos_at_col(line_start(p), edWantCol);
    edCurLine = line;
}

void insert_char(int c)
{
    char s[1];
    s[0] = (char)c;
    ed_insert(edCur, s, 1);
    edCur++;
    if (c == '\n') edCurLine++;
}

void insert_newline()
{
    /* keep the indentation; indent more after '{' */
    int ls = line_start(edCur);
    int n = 0;
    while (ls + n < edCur && (ed_at(ls + n) == ' ' || ed_at(ls + n) == '\t')) n++;
    int b = edCur - 1;
    while (b >= ls && ed_at(b) == ' ') b--;
    int brace = b >= ls && ed_at(b) == '{';
    insert_char('\n');
    /* copy the indentation from the line above (it is before the cursor) */
    doc_copy(DOC_TEXT, edCur, DOC_TEXT, ls, n);
    ed_changed(edCur);
    edCur += n;
    if (brace) { int k; for (k = 0; k < TAB_WIDTH; k++) insert_char(' '); }
}

/* typing '}' on a blank line removes one indentation step */
void insert_close_brace()
{
    int ls = line_start(edCur);
    int blank = 1;
    int i;
    for (i = ls; i < edCur; i++) if (ed_at(i) != ' ') { blank = 0; break; }
    if (blank && edCur - ls >= TAB_WIDTH) { ed_delete(edCur - TAB_WIDTH, TAB_WIDTH); edCur -= TAB_WIDTH; }
    insert_char('}');
}

void backspace()
{
    if (edCur == 0) return;
    if (ed_at(edCur - 1) == '\n') edCurLine--;
    ed_delete(edCur - 1, 1);
    edCur--;
}

void delete_forward()
{
    if (edCur >= ed_len()) return;
    ed_delete(edCur, 1);
}

void goto_line()
{
    char b[12];
    b[0] = 0;
    if (!prompt("Go to line: ", b, 12)) return;
    int n = 0;
    int i = 0;
    while (b[i] >= '0' && b[i] <= '9') n = n * 10 + (b[i++] - '0');
    if (n < 1) n = 1;
    set_cursor(line_pos(n - 1), -1);
    edWantCol = 0;
}

/* the first match of findText (n bytes) starting in from..to, or -1 */
int find_in(int n, int from, int to)
{
    if (to > ed_len() - n) to = ed_len() - n;
    int p = from;
    while (p <= to) {
        int k = to + n - p;              /* covers every start up to to */
        if (k > BLK) k = BLK;
        doc_read(DOC_TEXT, p, scanBuf, k);
        int last = k - n;
        int c0 = findText[0];
        int i;
        for (i = 0; i <= last; i++) {
            if (scanBuf[i] == c0) {
                int j = 1;
                while (j < n && scanBuf[i + j] == findText[j]) j++;
                if (j == n) return p + i;
            }
        }
        p += last + 1;
    }
    return -1;
}

void find_next()
{
    int n = str_len(findText);
    if (!n) return;
    int start = edCur + 1;
    int pass;
    for (pass = 0; pass < 2; pass++) {
        int p = pass == 0 ? find_in(n, start, ed_len()) : find_in(n, 0, start);
        if (p >= 0) {
            set_cursor(p, -1);
            selAnchor = p + n;              /* the match is selected */
            selBlock = 0;
            edWantCol = col_of(p);
            set_msg(pass ? "Found (wrapped)." : "", A_MSG);
            return;
        }
    }
    set_msg("Not found.", A_MSG);
}

void find()
{
    if (!prompt("Find: ", findText, 64)) return;
    sel_clear();
    edCur = edCur > 0 ? edCur - 1 : 0;
    find_next();
}

#include "ide_help.h"

void duplicate_line()
{
    int ls = line_start(edCur);
    int e = line_end(edCur);
    ed_insert(e, "\n", 1);
    doc_copy(DOC_TEXT, e + 1, DOC_TEXT, ls, e - ls);
    ed_changed(e);
    edCurLine++;
    edCur = edCur + (e - ls) + 1;
}

/* ---- mouse ---- */
int key_held(int a, int b)
{
    return narm_key_down((unsigned)a) > 0 || narm_key_down((unsigned)b) > 0;
}

/* The text line and visual column under the pointer (clamped to the text). */
int mouseLine;
int mouseCol;

void mouse_cell(int x, int y)
{
    int row = y / 16;
    int line = edTopLine + row - ED_TOP;
    if (line < 0) line = 0;
    if (line >= ed_lines()) line = ed_lines() - 1;
    /* nearest character boundary */
    int x0 = (edX + ED_GUTTER) * 8;
    int vc = edLeft + (x - x0 + 4) / 8;
    if (x < x0) vc = edLeft;
    if (vc < 0) vc = 0;
    mouseLine = line;
    mouseCol = vc;
}

int mouse_pos()
{
    return pos_at_col(line_pos(mouseLine), mouseCol);
}

/* start and end of the word at p, into dragStart0/1 */
void word_at(int p)
{
    int a = p;
    int b = p;
    int n = ed_len();
    if (p < n && is_word_char(ed_at(p))) {
        while (a > 0 && is_word_char(ed_at(a - 1))) a--;
        while (b < n && is_word_char(ed_at(b))) b++;
    } else if (p < n && ed_at(p) != '\n') b = p + 1;
    dragStart0 = a;
    dragStart1 = b;
}

/* the line holding p, with its newline */
void line_range_at(int p)
{
    dragStart0 = line_start(p);
    int nl = next_line(p);
    dragStart1 = nl < 0 ? ed_len() : nl;
}

/* Extends a drag to the pointer. */
void drag_to(int x, int y)
{
    /* past the top or bottom: the edge row (the view scrolls to follow) */
    if (y < ED_TOP * 16) y = ED_TOP * 16;
    if (y >= (ED_TOP + ED_ROWS) * 16) y = (ED_TOP + ED_ROWS) * 16 - 1;
    mouse_cell(x, y);
    if (dragMode == DRAG_BLOCK) {
        selCLine = mouseLine;
        selCCol = mouseCol;
        set_cursor(pos_at_col(line_pos(mouseLine), mouseCol), mouseLine);
        return;
    }
    int p = mouse_pos();
    if (dragMode == DRAG_TEXT) { set_cursor(p, mouseLine); return; }
    /* whole words or lines: the selection always covers the first one */
    int a;
    int b;
    if (dragMode == DRAG_WORDS) {
        int s0 = dragStart0;
        int s1 = dragStart1;
        word_at(p);
        a = dragStart0;
        b = dragStart1;
        dragStart0 = s0;
        dragStart1 = s1;
    } else {
        int s0 = dragStart0;
        int s1 = dragStart1;
        line_range_at(p);
        a = dragStart0;
        b = dragStart1;
        dragStart0 = s0;
        dragStart1 = s1;
    }
    if (a < dragStart0) { selAnchor = dragStart1; set_cursor(a, -1); }
    else { selAnchor = dragStart0; set_cursor(b, -1); }
}

/* While dragging past the edge of the text area, scroll a step at a time. */
void drag_tick()
{
    if (!dragMode || dragMode == DRAG_PANEL) return;
    int x = conMouseX;
    int y = conMouseY;
    int row = y / 16;
    int col = x / 8;
    int moved = 0;
    if (row < ED_TOP && edTopLine > 0) { scroll_to_line(edTopLine - 1); moved = 1; }
    else if (row >= ED_TOP + ED_ROWS && edTopLine + ED_ROWS < ed_lines()) { scroll_to_line(edTopLine + 1); moved = 1; }
    if (col >= CON_COLS - 1) { edLeft++; moved = 1; }
    else if (col < edX + ED_GUTTER && edLeft > 0 && dragMode != DRAG_LINES) { edLeft--; moved = 1; }
    if (moved) drag_to(x, y);
}

void handle_key(int k);

/* A button press in the file panel. */
void panel_press(int col, int row)
{
    int i = trTop[TR_PANEL] + row - ED_TOP;
    if (col == edX - 1) { dragMode = DRAG_PANEL; return; }
    if (row == ED_TOP + PN_ROWS) { pick_folder(); return; }
    if (i >= trCount[TR_PANEL]) { pnFocus = 1; return; }
    int twice = conMouseTime - lastClickTime < 400000u && i == pnClickRow;
    lastClickTime = conMouseTime;
    lastClickCol = -1;
    pnClickRow = i;
    trSel[TR_PANEL] = i;
    if (TR_FLAGS(TR_PANEL, i) & TR_DIR) {
        pnFocus = 1;
        if (twice) pnClickRow = -1;         /* the second click of a double click */
        else panel_activate(i, 0);
        return;
    }
    /* one click: a preview; two: the file keeps its tab */
    panel_activate(i, twice);
    pnFocus = 0;
}

void handle_mouse()
{
    unsigned t = conMouseType;
    int x = conMouseX;
    int y = conMouseY;
    int row = y / 16;
    int col = x / 8;
    if ((t & CON_MOUSE_WHEEL) && col < edX && !dragMode) {
        trTop[TR_PANEL] += conMouseWheel * 3;
        return;
    }
    if (t & CON_MOUSE_WHEEL) {
        if (key_held(HID_LSHIFT, HID_RSHIFT)) {
            edLeft += conMouseWheel * 4;
            if (edLeft < 0) edLeft = 0;
            followCursor = 0;
        } else scroll_to_line(edTopLine + conMouseWheel * 3);
        if (dragMode) drag_to(x, y);
    }
    if (t & CON_MOUSE_PRESS) {
        unsigned ch = conMouseChanged;
        if ((ch & CON_MOUSE_LEFT) && row == ROW_STATUS) {
            int key = bar_key_at(col);
            if (key) handle_key(key);
            return;
        }
        if (row == 0 && col >= edX) {
            /* the tabs: left shows one, its x or the middle button closes it */
            int tab = tab_at_col(col);
            if (tab == -2) return;
            pnFocus = 0;
            if (tab >= 0) tab_go(tab);
            if (tab == -1 || (ch & CON_MOUSE_MIDDLE)) { keep_cursor_visible(); draw_screen(); close_tab(); }
            return;
        }
        if (row < ED_TOP || row >= ED_TOP + ED_ROWS) return;
        if (col < edX) {
            if (ch & CON_MOUSE_LEFT) panel_press(col, row);
            return;
        }
        pnFocus = 0;
        lastWasCut = 0;
        followCursor = 1;
        mouse_cell(x, y);
        if ((ch & CON_MOUSE_MIDDLE) || ((ch & CON_MOUSE_LEFT) && key_held(HID_LALT, HID_RALT))) {
            /* a block of columns */
            selBlock = 1;
            selAnchor = -1;
            selALine = mouseLine;
            selACol = mouseCol;
            selCLine = mouseLine;
            selCCol = mouseCol;
            set_cursor(mouse_pos(), mouseLine);
            dragMode = DRAG_BLOCK;
            return;
        }
        if (!(ch & CON_MOUSE_LEFT)) return;
        /* double and triple clicks: same cell, within 400 ms */
        if (conMouseTime - lastClickTime < 400000u && col == lastClickCol && row == lastClickRow) clickCount++;
        else clickCount = 1;
        lastClickTime = conMouseTime;
        lastClickCol = col;
        lastClickRow = row;
        int p = mouse_pos();
        selBlock = 0;
        if (col < edX + ED_GUTTER - 1 || clickCount >= 3) {
            /* the line numbers, or a triple click: whole lines */
            line_range_at(p);
            selAnchor = dragStart0;
            set_cursor(dragStart1, -1);
            dragMode = DRAG_LINES;
        } else if (clickCount == 2) {
            word_at(p);
            selAnchor = dragStart0;
            set_cursor(dragStart1, mouseLine);
            dragMode = DRAG_WORDS;
        } else if (key_held(HID_LSHIFT, HID_RSHIFT)) {
            if (selAnchor < 0) selAnchor = edCur;
            set_cursor(p, mouseLine);
            dragMode = DRAG_TEXT;
        } else {
            selAnchor = p;
            set_cursor(p, mouseLine);
            dragMode = DRAG_TEXT;
        }
        edWantCol = col_of(edCur);
        return;
    }
    if (dragMode == DRAG_PANEL) {
        if (t & CON_MOUSE_MOVE) { pnWidth = col + 1; layout(); }
        if (!(conMouseButtons & CON_MOUSE_LEFT)) { dragMode = DRAG_NONE; save_session(); }
        return;
    }
    if ((t & CON_MOUSE_MOVE) && dragMode) {
        drag_to(x, y);
        edWantCol = col_of(edCur);
    }
    if (t & CON_MOUSE_RELEASE) {
        unsigned held = conMouseButtons;
        int done = dragMode == DRAG_BLOCK ? !(held & (CON_MOUSE_MIDDLE | CON_MOUSE_LEFT)) : !(held & CON_MOUSE_LEFT);
        if (dragMode && done) {
            dragMode = DRAG_NONE;
            if (!selBlock && selAnchor == edCur) selAnchor = -1;
        }
    }
}

/* ---- main loop ---- */
int is_move_key(int k)
{
    return k == CON_KEY_UP || k == CON_KEY_DOWN || k == CON_KEY_PAGEUP || k == CON_KEY_PAGEDOWN ||
           k == CON_KEY_LEFT || k == CON_KEY_RIGHT || k == CON_KEY_HOME || k == CON_KEY_END;
}

/* F4: to the file panel (showing it) and back. */
void panel_focus()
{
    if (pnFocus) { pnFocus = 0; return; }
    if (!pnShown) { pnShown = 1; layout(); }
    pnFocus = 1;
    tree_view(TR_PANEL, PN_ROWS, 1);
}

/* the next (d = 1) or previous (-1) tab */
void tab_step(int d)
{
    if (tabCount > 1) tab_go((tabCur + d + tabCount) % tabCount);
}

void handle_key(int k)
{
    int mods = con_key_mods();
    int keepCol = 0;
    int cut = 0;
    if (pnFocus) {
        if (panel_key(k)) return;
        /* the rest: commands only, nothing that edits the text */
        if (k == 6 || k == 7 || k == 12) pnFocus = 0;                   /* find, go to line */
        else if (k < 0x100 && k != 19 && k != 15 && k != 18 && k != 2 && k != 17 && k != 14 && k != 23 && k != 5 && k != 9) return;
        else if (k > CON_KEY_F12 && !(mods & CON_MOD_CTRL)) return;
        else if (is_move_key(k) && k != CON_KEY_PAGEUP && k != CON_KEY_PAGEDOWN) return;
    }
    followCursor = 1;
    if (mods & CON_MOD_CTRL) {
        if (k == 9) { tab_step(mods & CON_MOD_SHIFT ? -1 : 1); return; }
        if (k == CON_KEY_PAGEUP) { tab_step(-1); return; }
        if (k == CON_KEY_PAGEDOWN) { tab_step(1); return; }
    }
    if (is_move_key(k)) {
        if (mods & CON_MOD_SHIFT) {
            /* extend (or start) a text selection */
            if (selBlock || selAnchor < 0) { selBlock = 0; selAnchor = edCur; }
        } else if (has_selection() && !selBlock && (k == CON_KEY_LEFT || k == CON_KEY_RIGHT)) {
            /* Left / Right go to that end of the selection */
            int p = k == CON_KEY_LEFT ? sel_start() : sel_end();
            sel_clear();
            set_cursor(p, -1);
            edWantCol = col_of(edCur);
            lastWasCut = 0;
            return;
        } else sel_clear();
    }
    if (k == CON_KEY_F1) help_at_cursor();
    else if (k == CON_KEY_F2 || k == 19) save_file();                   /* Ctrl+S */
    else if (k == CON_KEY_F3 || k == 15) open_prompt();                 /* Ctrl+O */
    else if (k == CON_KEY_F4) { panel_focus(); return; }
    else if (k == 5) { pnShown = !pnShown; layout(); save_session(); }  /* Ctrl+E */
    else if (k == CON_KEY_F6) { pick_folder(); return; }
    else if (k == CON_KEY_F8) goto_error();
    else if (k == 23) { close_tab(); return; }                          /* Ctrl+W */
    else if (k == CON_KEY_F5 || k == 18) run_program();                 /* Ctrl+R */
    else if (k == CON_KEY_F7 || k == 2) build();                        /* Ctrl+B */
    else if (k == CON_KEY_F10 || k == 17) { if (confirm_quit()) quitting = 1; }   /* Ctrl+Q */
    else if (k == 14) new_file();                                       /* Ctrl+N */
    else if (k == 6) find();                                            /* Ctrl+F */
    else if (k == 12) find_next();                                      /* Ctrl+L */
    else if (k == 7) { sel_clear(); goto_line(); }                      /* Ctrl+G */
    else if (k == 1) { selBlock = 0; selAnchor = 0; set_cursor(ed_len(), ed_lines() - 1); }   /* Ctrl+A */
    else if (k == 3) copy_selection();                                  /* Ctrl+C */
    else if (k == 24) { copy_selection(); delete_selection(); }         /* Ctrl+X */
    else if (k == 22 || k == 21) paste();                               /* Ctrl+V, Ctrl+U */
    else if (k == 11) { cut_line(); cut = 1; }                          /* Ctrl+K */
    else if (k == 4) { sel_clear(); duplicate_line(); }                 /* Ctrl+D */
    else if (k == 27) sel_clear();
    else if (k == CON_KEY_UP) { move_vert(-1); keepCol = 1; }
    else if (k == CON_KEY_DOWN) { move_vert(1); keepCol = 1; }
    else if (k == CON_KEY_PAGEUP) { move_vert(-(ED_ROWS - 1)); keepCol = 1; }
    else if (k == CON_KEY_PAGEDOWN) { move_vert(ED_ROWS - 1); keepCol = 1; }
    else if (k == CON_KEY_LEFT) { if (edCur > 0) { edCur--; if (ed_at(edCur) == '\n') edCurLine--; } }
    else if (k == CON_KEY_RIGHT) { if (edCur < ed_len()) { if (ed_at(edCur) == '\n') edCurLine++; edCur++; } }
    else if (k == CON_KEY_HOME) {
        if (mods & CON_MOD_CTRL) set_cursor(0, 0);
        else {
            /* first non-blank, then column 0 */
            int ls = line_start(edCur);
            int f = ls;
            while (f < ed_len() && (ed_at(f) == ' ' || ed_at(f) == '\t')) f++;
            edCur = edCur == f ? ls : f;
        }
    }
    else if (k == CON_KEY_END) {
        if (mods & CON_MOD_CTRL) set_cursor(ed_len(), ed_lines() - 1);
        else edCur = line_end(edCur);
    }
    else if (k == 8 || k == CON_KEY_DELETE) {
        if (has_selection()) delete_selection();
        else if (k == 8) backspace();
        else delete_forward();
        sel_clear();
    }
    else if (k == '\n' || k == 9 || (k >= 32 && k < 127)) {
        /* typing replaces the selection */
        if (has_selection()) delete_selection();
        sel_clear();
        if (k == '\n') insert_newline();
        else if (k == 9) { int s = TAB_WIDTH - col_of(edCur) % TAB_WIDTH; while (s-- > 0) insert_char(' '); }
        else if (k == '}') insert_close_brace();
        else insert_char(k);
    }
    if (selAnchor == edCur && !selBlock && !(mods & CON_MOD_SHIFT)) selAnchor = -1;
    if (!keepCol) edWantCol = col_of(edCur);
    lastWasCut = cut;
    if (k != CON_KEY_F5 && k != 18 && k != CON_KEY_F7 && k != 2 && msgAttr == A_MSG_OK && edModified) set_msg("", A_MSG);
}

void find_ide_dir()
{
    char p[PATH_MAX];
    unsigned st = 1;
    ideDir[0] = 0;
    ideStorage = 1;
    if (narm_get_program_path(p, PATH_MAX, &st) > 0) {
        int i = str_len(p);
        while (i > 0 && p[i - 1] != '/') i--;
        if (i > 1) i--;          /* drop the trailing '/' unless it is the root */
        p[i] = 0;
        if (i == 1 && p[0] == '/') p[0] = 0;
        str_copy(ideDir, p, PATH_MAX);
        ideStorage = st;
    }
}

/* Opens what was open last time, or the new-program template. */
void start_session()
{
    char file[PATH_MAX];
    char line[PATH_MAX + 24];
    char last[PATH_MAX];
    char path[PATH_MAX];
    unsigned st;
    char *v;
    int haveFolder = 0;
    ide_file("last.txt", file);
    sesPos = 0;
    last[0] = 0;
    if (session_line(file, line, PATH_MAX + 24)) str_copy(last, line, PATH_MAX);
    while (session_line(file, line, PATH_MAX + 24)) {
        v = after_word(line, "folder");
        if (v) { parse_path(v, path, &st); tree_open(TR_PANEL, path, st, 0); haveFolder = 1; }
        v = after_word(line, "panel");
        if (v) {
            pnWidth = 0;
            while (*v >= '0' && *v <= '9') { pnWidth = pnWidth * 10 + (*v - '0'); v++; }
            pnShown = v[0] == ' ' && v[1] == '1';
        }
        v = after_word(line, "tab");
        if (v) {
            /* read when it is first shown */
            parse_path(v, path, &st);
            vm_fill(SEG_TABS, tabCount * TAB_REC, TAB_REC);
            SET_TABW(tabCount, TB_HEAD, -1);
            SET_TABW(tabCount, TB_STORAGE, (int)st);
            SET_TABW(tabCount, TB_PINNED, 1);
            vm_write(SEG_TABS, tabCount * TAB_REC + TB_PATH, (unsigned char *)path, PATH_MAX);
            tabCount++;
        }
    }
    if (!haveFolder) {
        /* the folder of the last file, or the root of the IDE's drive */
        str_copy(path, "/", PATH_MAX);
        st = ideStorage;
        if (last[0]) { parse_path(last, path, &st); path_up(path); }
        tree_open(TR_PANEL, path, st, 0);
    }
    if (last[0] && open_path(last, 1)) set_msg("Welcome back. F1 shows the keys and the function list.", A_MSG);
    else if (tabCount) tab_enter(tabCount - 1);
    else {
        new_file();
        set_msg("Welcome to the NCC IDE. F1 shows the help; F5 runs this program.", A_MSG);
    }
}

int main()
{
    find_ide_dir();
    /* text pages that do not fit in RAM go next to the IDE */
    str_copy(nccTmpDir, ideDir, NCC_PATH_MAX);
    nccTmpStorage = ideStorage;
    vm_init();
    doc_init(DOC_TEXT);
    doc_init(DOC_CLIP);
    con_init();
    con_mouse_enable(1);
    ed_clear();
    edStorage = ideStorage;
    set_msg("Welcome to the NCC IDE. F1 shows the keys.", A_MSG);
    start_session();
    layout();
    pnFocusSeen = conFocusGained;
    while (!quitting) {
        if (followCursor) keep_cursor_visible();
        draw_screen();
        int k;
        if (dragMode) k = con_getkey_timeout(40);
        else if (pnShown && trPending[TR_PANEL]) k = con_getkey_timeout(0);
        else k = con_getkey_timeout(1000);
        if (conCloseRequested) { if (confirm_quit()) break; conCloseRequested = 0; continue; }
        if (conFocusGained != pnFocusSeen) {
            /* another program had the screen: it may have changed the files */
            pnFocusSeen = conFocusGained;
            tree_refresh(TR_PANEL);
        }
        if (k == 0) {
            drag_tick();
            if (pnShown && !dragMode) tree_tick(TR_PANEL);
            continue;
        }
        if (k == CON_KEY_MOUSE) { handle_mouse(); continue; }
        handle_key(k);
    }
    save_session();
    vm_done();
    return 0;
}
