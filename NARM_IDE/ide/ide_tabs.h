/* ide_tabs.h: the open files of the IDE, one tab each.
 *
 * The editor always works on text DOC_TEXT and the ed* variables. Leaving a
 * tab writes those to its record in paged memory; entering one reads them
 * back. A file with unsaved changes keeps its text (a chain of blocks, see
 * ide.c) while another one is shown; an unchanged file is read from the
 * drive again when it is next shown. There is no limit on the number of tabs.
 *
 * A file opened from the file panel is a preview until it is edited or
 * double-clicked: the next file opened takes over its tab.
 */
#define SEG_TABS 6
#define TAB_REC 256              /* a power of two, so a record never crosses a page */
#define TABW(i, f) vm_r32(SEG_TABS, (i) * TAB_REC + (f))
#define SET_TABW(i, f, v) vm_w32(SEG_TABS, (i) * TAB_REC + (f), (v))
#define TB_HEAD 0                /* first block, or -1: the file is on the drive */
#define TB_TAIL 4
#define TB_LEN 8
#define TB_NL 12
#define TB_STORAGE 16
#define TB_LINE 20
#define TB_COL 24
#define TB_TOP 28
#define TB_LEFT 32
#define TB_MODIFIED 36
#define TB_PINNED 40
#define TB_PATH 128              /* PATH_MAX bytes */

int tabCount;
int tabCur = -1;                 /* the tab in the editor */
int tabFirst;                    /* first tab on screen */

/* clickable parts of the tab bar */
#define TAB_HITS 80
int tabHitCol[TAB_HITS];
int tabHitTab[TAB_HITS];         /* the tab, or -1 for the current tab's close mark */
int tabHits;

void tab_path(int i, char *out)
{
    if (i == tabCur) str_copy(out, edPath, PATH_MAX);
    else vm_cstr(SEG_TABS, i * TAB_REC + TB_PATH, out, PATH_MAX);
}

int tab_modified(int i) { return i == tabCur ? edModified : TABW(i, TB_MODIFIED); }
unsigned tab_storage(int i) { return i == tabCur ? edStorage : (unsigned)TABW(i, TB_STORAGE); }

/* The tab of a file, or -1. */
int tab_find(char *path, unsigned storage)
{
    char p[PATH_MAX];
    int i;
    for (i = 0; i < tabCount; i++) {
        if (tab_storage(i) != storage) continue;
        tab_path(i, p);
        if (p[0] && path_eq(p, path)) return i;
    }
    return -1;
}

/* Puts the current tab away. The editor has no text until tab_enter,
 * ed_clear or load_file2 gives it one. */
void tab_leave()
{
    int i = tabCur;
    if (i < 0) return;
    SET_TABW(i, TB_STORAGE, (int)edStorage);
    SET_TABW(i, TB_LINE, edCurLine);
    SET_TABW(i, TB_COL, col_of(edCur));
    SET_TABW(i, TB_TOP, edTopLine);
    SET_TABW(i, TB_LEFT, edLeft);
    SET_TABW(i, TB_MODIFIED, edModified);
    SET_TABW(i, TB_PINNED, edPinned);
    vm_write(SEG_TABS, i * TAB_REC + TB_PATH, (unsigned char *)edPath, PATH_MAX);
    if (edModified || !edPath[0]) {
        SET_TABW(i, TB_HEAD, docHead[DOC_TEXT]);
        SET_TABW(i, TB_TAIL, docTail[DOC_TEXT]);
        SET_TABW(i, TB_LEN, docLen[DOC_TEXT]);
        SET_TABW(i, TB_NL, docNl[DOC_TEXT]);
        docHead[DOC_TEXT] = -1;
    } else {
        doc_release(DOC_TEXT);
        SET_TABW(i, TB_HEAD, -1);
    }
    tabCur = -1;
}

/* Shows tab i (after tab_leave). */
void tab_enter(int i)
{
    int head = TABW(i, TB_HEAD);
    int line = TABW(i, TB_LINE);
    int col = TABW(i, TB_COL);
    int top = TABW(i, TB_TOP);
    int left = TABW(i, TB_LEFT);
    char m[CON_COLS + 1];
    ed_clear();
    vm_cstr(SEG_TABS, i * TAB_REC + TB_PATH, edPath, PATH_MAX);
    edStorage = (unsigned)TABW(i, TB_STORAGE);
    edPinned = TABW(i, TB_PINNED);
    str_copy(m, edStorage == 1 ? "sd:" : "flash:", CON_COLS + 1);
    str_cat(m, edPath, CON_COLS + 1);
    set_msg(edPath[0] ? m : "", A_MSG);
    if (head >= 0) {
        doc_release(DOC_TEXT);
        docHead[DOC_TEXT] = head;
        docTail[DOC_TEXT] = TABW(i, TB_TAIL);
        docLen[DOC_TEXT] = TABW(i, TB_LEN);
        docNl[DOC_TEXT] = TABW(i, TB_NL);
        doc_cache_head(DOC_TEXT);
        edModified = TABW(i, TB_MODIFIED);
    } else {
        int r = load_file2(edPath, edStorage);
        if (r == 0) {
            str_cat(m, " is gone. Saving creates it again.", CON_COLS + 1);
            set_msg(m, A_MSG_ERR);
        } else if (r < 0) {
            /* never leave an empty text under the file's name: saving would wipe it */
            str_cat(m, r == -2 ? " is not a text file now." : ": read error.", CON_COLS + 1);
            set_msg(m, A_MSG_ERR);
            edPath[0] = 0;
        }
    }
    tabCur = i;
    builtOk = 0;
    if (line >= ed_lines()) line = ed_lines() - 1;
    set_cursor(pos_at_col(line_pos(line), col), line);
    edWantCol = col_of(edCur);
    edLeft = left;
    scroll_to_line(top);
    if (line < edTopLine || line >= edTopLine + ED_ROWS) followCursor = 1;
}

void tab_go(int i)
{
    if (i == tabCur || i < 0 || i >= tabCount) return;
    tab_leave();
    tab_enter(i);
}

/* Makes a tab for another file and leaves it current, with no text yet: the
 * current tab if it is only a preview, else a new one after it. */
void tab_new()
{
    if (tabCur >= 0 && !edPinned && !edModified) return;
    int at = tabCur + 1;
    int i;
    tab_leave();
    for (i = tabCount; i > at; i--) vm_copy(SEG_TABS, i * TAB_REC, SEG_TABS, (i - 1) * TAB_REC, TAB_REC);
    tabCount++;
    tabCur = at;
}

/* Drops the current tab and shows its neighbour, if there is one. */
void tab_drop()
{
    int i = tabCur;
    int j;
    for (j = i; j + 1 < tabCount; j++) vm_copy(SEG_TABS, j * TAB_REC, SEG_TABS, (j + 1) * TAB_REC, TAB_REC);
    tabCount--;
    tabCur = -1;
    if (i >= tabCount) i--;
    if (i >= 0) tab_enter(i);
}

/* Saves the other tabs with changes (all but untitled ones), so a build sees
 * the headers being edited. Returns 0 on a write error. */
int save_other_tabs()
{
    char p[PATH_MAX];
    int i;
    for (i = 0; i < tabCount; i++) {
        if (i == tabCur || !TABW(i, TB_MODIFIED)) continue;
        tab_path(i, p);
        if (!p[0]) continue;
        if (save_text(p, tab_storage(i), TABW(i, TB_HEAD)) < 0) return 0;
        SET_TABW(i, TB_MODIFIED, 0);
        doc_release_chain(TABW(i, TB_HEAD));
        SET_TABW(i, TB_HEAD, -1);
    }
    return 1;
}

/* ---- the tab bar (screen row 0, right of the panel) ---- */
/* what a tab shows: " name " with a * for unsaved changes */
void tab_label(int i, char *out)
{
    char p[PATH_MAX];
    tab_path(i, p);
    str_copy(out, " ", CON_COLS);
    str_cat(out, p[0] ? base_name(p) : "untitled.c", 30);
    if (tab_modified(i)) str_cat(out, "*", CON_COLS);
    str_cat(out, i == tabCur ? " x " : " ", CON_COLS);
}

void draw_tabs()
{
    char t[CON_COLS + 1];
    int i;
    int k;
    int room = CON_COLS - edX;
    /* scroll so that the current tab fits */
    if (tabFirst > tabCur) tabFirst = tabCur;
    if (tabFirst < 0) tabFirst = 0;
    for (;;) {
        int w = 1;
        for (i = tabFirst; i <= tabCur; i++) { tab_label(i, t); w += str_len(t) + 1; }
        if (w <= room || tabFirst >= tabCur) break;
        tabFirst++;
    }
    int col = edX;
    con_set(col++, 0, tabFirst > 0 ? '<' : ' ', A_BAR);
    tabHits = 0;
    for (i = tabFirst; i < tabCount && col < CON_COLS && tabHits < TAB_HITS - 2; i++) {
        int pinned = i == tabCur ? edPinned : TABW(i, TB_PINNED);
        int a = i == tabCur ? A_TAB_CUR : A_BAR;
        if (!pinned) a = i == tabCur ? A_TAB_PREVIEW : A_BAR_DIM;
        tab_label(i, t);
        tabHitCol[tabHits] = col;
        tabHitTab[tabHits++] = i;
        int n = str_len(t);
        for (k = 0; k < n; k++) {
            if (i == tabCur && k == n - 2) { tabHitCol[tabHits] = col; tabHitTab[tabHits++] = -1; }
            con_set(col++, 0, t[k], a);
        }
        if (col < CON_COLS) { tabHitCol[tabHits] = col; tabHitTab[tabHits++] = -2; con_set(col++, 0, ' ', A_BAR); }
    }
    if (i < tabCount) con_set(CON_COLS - 1, 0, '>', A_BAR);
    con_fill(col, 0, ' ', A_BAR);
    if (col < CON_COLS && tabHits < TAB_HITS) { tabHitCol[tabHits] = col; tabHitTab[tabHits++] = -2; }
}

/* The tab at a column of the bar; -1: the close mark, -2: nothing. */
int tab_at_col(int col)
{
    int k;
    int r = -2;
    for (k = 0; k < tabHits; k++) if (tabHitCol[k] <= col) r = tabHitTab[k];
    return r;
}
