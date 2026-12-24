/* ide_panel.h: the file panel on the left, and the folder picker (F6). */

#define PN_ROWS (ED_ROWS - 1)    /* tree rows; the last panel row is "F6 Open folder" */
#define PN_MIN 12
#define PN_MAX 44

/* The panel's width (its last column is the separator) moves the editor. */
void layout()
{
    if (pnWidth < PN_MIN) pnWidth = PN_MIN;
    if (pnWidth > PN_MAX) pnWidth = PN_MAX;
    edX = pnShown ? pnWidth : 0;
    edCols = CON_COLS - edX - ED_GUTTER;
    if (!pnShown) pnFocus = 0;
    con_split(edX);
    followCursor = 1;
}

/* Clamps a tree's scroll position; `follow` keeps the selected row on screen. */
void tree_view(int t, int rows, int follow)
{
    if (trSel[t] >= trCount[t]) trSel[t] = trCount[t] - 1;
    if (trSel[t] < 0) trSel[t] = 0;
    if (follow) {
        if (trSel[t] < trTop[t]) trTop[t] = trSel[t];
        if (trSel[t] >= trTop[t] + rows) trTop[t] = trSel[t] - rows + 1;
    }
    if (trTop[t] > trCount[t] - rows) trTop[t] = trCount[t] - rows;
    if (trTop[t] < 0) trTop[t] = 0;
}

/* Writes s in columns col..end-1, padded; a cut name ends with '~'. */
void put_cell(int col, int end, int row, char *s, int attr)
{
    int n = str_len(s);
    int i = 0;
    int w = end - col;
    while (col < end) {
        int c = i < n ? s[i] : ' ';
        if (n > w && col == end - 1) c = '~';
        con_set(col++, row, c, attr);
        i++;
    }
}

/* text files of a program, other files, folders */
int file_attr(char *name)
{
    if (ends_with(name, ".c") || ends_with(name, ".h") || ends_with(name, ".tc") || ends_with(name, ".tch")) return A_PN_SOURCE;
    if (ends_with(name, ".narm") || ends_with(name, ".tmp") || ends_with(name, ".sav")) return A_PN_DIM;
    return A_PN;
}

void draw_panel()
{
    char name[256];
    char t[CON_COLS + 1];
    char path[PATH_MAX];
    int r;
    int k;
    int end = edX - 1;
    if (!edX) return;
    put_cell(0, edX, 0, pnFocus ? " FILES  Enter: open" : " FILES", A_BAR);
    int others = 0;                 /* some other tab has unsaved changes */
    for (k = 0; k < tabCount; k++) if (k != tabCur && TABW(k, TB_MODIFIED)) others = 1;
    char *here = base_name(edPath);
    tree_view(TR_PANEL, PN_ROWS, 0);
    for (r = 0; r < PN_ROWS; r++) {
        int i = trTop[TR_PANEL] + r;
        int row = ED_TOP + r;
        int a = A_PN;
        t[0] = 0;
        if (i < trCount[TR_PANEL]) {
            int fl = TR_FLAGS(TR_PANEL, i);
            int d = fl >> 8;
            tree_name(TR_PANEL, i, name, 256);
            if (i == 0) {
                str_copy(path, name, PATH_MAX);
                str_copy(t, fl & TR_OPEN ? "v " : "> ", CON_COLS + 1);
                if (path[1]) str_cat(t, base_name(path), CON_COLS + 1);
                else str_cat(t, trStorage[TR_PANEL] == 1 ? "sd:/" : "flash:/", CON_COLS + 1);
                a = A_PN_DIR;
            } else {
                for (k = 1; k < d && k < 20; k++) str_cat(t, " ", CON_COLS + 1);
                if (fl & TR_DIR) {
                    str_cat(t, fl & TR_OPEN ? "v " : "> ", CON_COLS + 1);
                    a = A_PN_DIR;
                } else {
                    a = file_attr(name);
                    str_cat(t, "  ", CON_COLS + 1);
                    int cur = edPath[0] && path_eq(name, here) && edStorage == trStorage[TR_PANEL] &&
                              tree_path(TR_PANEL, i, path) && path_eq(path, edPath);
                    int mod = cur && edModified;
                    if (!cur && others && tree_path(TR_PANEL, i, path)) {
                        k = tab_find(path, trStorage[TR_PANEL]);
                        mod = k >= 0 && tab_modified(k);
                    }
                    if (cur) a = A_PN_OPEN;
                    if (mod) t[str_len(t) - 1] = '*';
                }
                str_cat(t, name, CON_COLS + 1);
            }
            if (i == trSel[TR_PANEL]) a = pnFocus ? A_PN_SEL : (a & 15) | A_PN_SEL_BG;
        } else if (i == trCount[TR_PANEL] && i <= 1) {
            if (trError[TR_PANEL]) str_copy(t, "  (cannot read it)", CON_COLS + 1);
            else if (trPending[TR_PANEL]) str_copy(t, "  (reading)", CON_COLS + 1);
            else if (i == 1 && (TR_FLAGS(TR_PANEL, 0) & TR_OPEN)) str_copy(t, "  (empty)", CON_COLS + 1);
            a = A_PN_DIM;
        }
        put_cell(0, end, row, t, a);
        con_set(end, row, '|', A_PN_EDGE);
    }
    put_cell(0, end, ED_TOP + PN_ROWS, " F6 Open folder", A_BAR);
    con_set(end, ED_TOP + PN_ROWS, '|', A_PN_EDGE);
}

void open_folder(char *path, unsigned storage)
{
    tree_open(TR_PANEL, path, storage, 0);
    pnShown = 1;
    layout();
    save_session();
}

/* Opens or closes a folder row, or opens a file row; `pin` keeps its tab. */
void panel_activate(int i, int pin)
{
    char path[PATH_MAX];
    char spec[PATH_MAX + 8];
    if (i < 0 || i >= trCount[TR_PANEL]) return;
    int fl = TR_FLAGS(TR_PANEL, i);
    if (fl & TR_DIR) {
        if (fl & TR_OPEN) tree_close(TR_PANEL, i);
        else tree_scan(TR_PANEL, i);
        return;
    }
    if (!tree_path(TR_PANEL, i, path)) { set_msg("The path is too long (127 characters at most).", A_MSG_ERR); return; }
    job_path(spec, path, trStorage[TR_PANEL], PATH_MAX + 8);
    open_path(spec, pin);
}

/* Keys while the panel has the focus. Returns 0 for keys it does not use. */
int panel_key(int k)
{
    int t = TR_PANEL;
    int i = trSel[t];
    if (!trCount[t]) { if (k == 27) pnFocus = 0; return k == 27; }
    int fl = TR_FLAGS(t, i);
    if (con_key_mods() & CON_MOD_CTRL) return 0;
    if (k == 27) pnFocus = 0;
    else if (k == CON_KEY_UP) trSel[t]--;
    else if (k == CON_KEY_DOWN) trSel[t]++;
    else if (k == CON_KEY_PAGEUP) trSel[t] -= PN_ROWS - 1;
    else if (k == CON_KEY_PAGEDOWN) trSel[t] += PN_ROWS - 1;
    else if (k == CON_KEY_HOME) trSel[t] = 0;
    else if (k == CON_KEY_END) trSel[t] = trCount[t] - 1;
    else if (k == CON_KEY_RIGHT) {
        if (fl & TR_DIR) { if (fl & TR_OPEN) trSel[t]++; else panel_activate(i, 0); }
    }
    else if (k == CON_KEY_LEFT) {
        if ((fl & TR_DIR) && (fl & TR_OPEN)) panel_activate(i, 0);
        else trSel[t] = tree_parent(t, i);
    }
    else if (k == '\n') {
        panel_activate(i, 1);
        if (!(fl & TR_DIR)) pnFocus = 0;
    }
    else if (k == ' ') panel_activate(i, 0);
    else if (k > 32 && k < 127) {
        /* the next name starting with that letter */
        int n = trCount[t];
        int j;
        for (j = 1; j <= n; j++) {
            int q = (i + j) % n;
            tree_name(t, q, trName, 256);
            if (q > 0 && lower(trName[0]) == lower(k)) { trSel[t] = q; break; }
        }
    }
    else if (k != 8 && k != 9 && k != CON_KEY_DELETE) return 0;
    tree_view(t, PN_ROWS, 1);
    return 1;
}

/* ---- folder picker ---- */
#define PK_ROWS 24
#define PK_TOP 3
#define PK_FIXED 4               /* open this folder, up, sd:/, flash:/ */

/* the parent of a folder path, in place */
void path_up(char *p)
{
    int i = str_len(p) - str_len(base_name(p));
    if (i > 1) i--;
    p[i] = 0;
}

/* Lets the user walk the drives and choose a folder for the panel. */
void pick_folder()
{
    char path[PATH_MAX];
    char t[CON_COLS + 1];
    unsigned st = trCount[TR_PANEL] ? trStorage[TR_PANEL] : ideStorage;
    int sel = 0;
    int top = 0;
    int r;
    int follow = 1;
    str_copy(path, "/", PATH_MAX);
    if (trCount[TR_PANEL]) tree_name(TR_PANEL, 0, path, PATH_MAX);
    tree_open(TR_PICK, path, st, 1);
    con_split(0);
    con_show_cursor(0);
    for (;;) {
        /* rows: the fixed ones, then the folders (tree rows 1..) */
        int n = PK_FIXED + trCount[TR_PICK] - 1;
        if (sel >= n) sel = n - 1;
        if (sel < 0) sel = 0;
        if (follow) {
            if (sel < top) top = sel;
            if (sel >= top + PK_ROWS) top = sel - PK_ROWS + 1;
        }
        if (top > n - PK_ROWS) top = n - PK_ROWS;
        if (top < 0) top = 0;
        draw_bar(0, " OPEN FOLDER");
        for (r = 1; r < CON_ROWS - 1; r++) con_fill(0, r, ' ', A_TEXT);
        str_copy(t, st == 1 ? "sd:" : "flash:", CON_COLS + 1);
        str_cat(t, path, CON_COLS + 1);
        con_write(2, 1, t, A_KEYWORD);
        for (r = 0; r < PK_ROWS && top + r < n; r++) {
            int i = top + r;
            int a = A_TEXT;
            if (i == 0) { str_copy(t, "[ Open this folder ]", CON_COLS + 1); a = A_PREPROC; }
            else if (i == 1) str_copy(t, "..       up one folder", CON_COLS + 1);
            else if (i == 2) str_copy(t, "sd:/      SD card", CON_COLS + 1);
            else if (i == 3) str_copy(t, "flash:/   internal flash", CON_COLS + 1);
            else {
                vm_cstr(TR_NAMES(TR_PICK), TR_NAME(TR_PICK, i - PK_FIXED + 1), t, 74);
                str_cat(t, "/", CON_COLS + 1);
                a = A_STRING;
            }
            put_cell(2, 78, PK_TOP + r, t, i == sel ? A_PROMPT : a);
        }
        if (trError[TR_PICK]) con_write(2, 28, "This drive cannot be read. Is the card in?", A_MSG_ERR);
        else if (trPending[TR_PICK]) con_write(2, 28, "Reading...", A_COMMENT);
        draw_bar(ROW_STATUS, " ~Enter~ Go in   ~F6~ Open this folder   ~Backspace~ Up   ~Esc~ Cancel");
        int k = con_getkey_timeout(trPending[TR_PICK] ? 0 : 1000);
        if (k == 0) { tree_tick(TR_PICK); continue; }
        int go = 0;                 /* act on row sel */
        follow = 1;
        if (k == 27) break;
        if (k == CON_KEY_UP) sel--;
        else if (k == CON_KEY_DOWN) sel++;
        else if (k == CON_KEY_PAGEUP) sel -= PK_ROWS - 1;
        else if (k == CON_KEY_PAGEDOWN) sel += PK_ROWS - 1;
        else if (k == CON_KEY_HOME) sel = 0;
        else if (k == CON_KEY_END) sel = n - 1;
        else if (k == '\n' || k == CON_KEY_RIGHT) go = 1;
        else if (k == CON_KEY_F6) { sel = 0; go = 1; }
        else if (k == 8 || k == CON_KEY_LEFT) { sel = 1; go = 1; }
        else if (k == CON_KEY_MOUSE) {
            follow = 0;
            if (conMouseType & CON_MOUSE_WHEEL) top += conMouseWheel * 3;
            if ((conMouseType & CON_MOUSE_PRESS) && (conMouseChanged & CON_MOUSE_LEFT)) {
                int row = conMouseY / 16;
                int b = bar_key_at(conMouseX / 8);
                if (row == ROW_STATUS && b == CON_KEY_F6) { sel = 0; go = 1; }
                else if (row >= PK_TOP && row < PK_TOP + PK_ROWS && top + row - PK_TOP < n) {
                    sel = top + row - PK_TOP;
                    go = 1;
                }
            }
        }
        else if (k > 32 && k < 127) {
            int m = trCount[TR_PICK];
            int j;
            int from = sel >= PK_FIXED ? sel - PK_FIXED + 1 : 0;
            for (j = 1; j <= m; j++) {
                int q = (from + j) % m;
                tree_name(TR_PICK, q, trName, 256);
                if (q > 0 && lower(trName[0]) == lower(k)) { sel = q + PK_FIXED - 1; break; }
            }
        }
        if (!go) continue;
        if (sel == 0) {
            open_folder(path, st);
            pnFocus = 1;
            break;
        }
        if (sel == 1) path_up(path);
        else if (sel == 2 || sel == 3) { str_copy(path, "/", PATH_MAX); st = sel == 2 ? 1 : 0; }
        else {
            char sub[PATH_MAX];
            if (!tree_path(TR_PICK, sel - PK_FIXED + 1, sub)) continue;
            str_copy(path, sub, PATH_MAX);
        }
        tree_open(TR_PICK, path, st, 1);
        sel = 0;
        top = 0;
    }
    trCount[TR_PICK] = 0;
    trPending[TR_PICK] = 0;
    con_split(edX);
}
