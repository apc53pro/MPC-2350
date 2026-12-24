/* ide_tree.h: folder listings for the IDE, as trees of rows (no drawing).
 *
 * A tree is a flat list of rows in display order: row 0 is the root folder,
 * and the contents of an open folder follow it, one level deeper, folders
 * first, then by name. Rows and names live in paged memory (ncc_vm.tch), so
 * a folder can hold any number of files.
 *
 * narm_dir_entry(path, i) walks the folder from its start on every call, so
 * a big folder is slow to read. tree_tick() therefore reads for a few
 * milliseconds at a time while the IDE waits for keys, and the list fills in
 * as it goes. Reading an open folder again (tree_refresh) keeps the rows
 * that still exist, so nothing flickers or closes.
 *
 * Tree 0 is the file panel, tree 1 the folder picker.
 */
#define TR_PANEL 0
#define TR_PICK 1

/* row flags; the depth is flags >> 8 */
#define TR_DIR 1
#define TR_OPEN 2                /* a folder whose contents are shown */
#define TR_SCAN 4                /* a folder still being read */
#define TR_SEEN 8                /* found by the current read of its folder */

/* row record: name offset, flags, next directory index to read, unused */
#define TR_ROWS(t) (2 + (t) * 2)          /* segments */
#define TR_NAMES(t) (3 + (t) * 2)
#define TR_NAME(t, i) vm_r32(TR_ROWS(t), (i) * 16)
#define TR_FLAGS(t, i) vm_r32(TR_ROWS(t), (i) * 16 + 4)
#define SET_TR_FLAGS(t, i, v) vm_w32(TR_ROWS(t), (i) * 16 + 4, (v))
#define TR_NEXT(t, i) vm_r32(TR_ROWS(t), (i) * 16 + 8)
#define SET_TR_NEXT(t, i, v) vm_w32(TR_ROWS(t), (i) * 16 + 8, (v))
#define TR_DEPTH(t, i) (TR_FLAGS(t, i) >> 8)

int trCount[2];                  /* rows; 0 = no folder */
int trNameEnd[2];
int trSel[2];                    /* selected row */
int trTop[2];                    /* first row on screen */
int trPending[2];                /* some folder may still have to be read */
int trHint[2];                   /* the row read last */
int trDirsOnly[2];
int trError[2];                  /* the root cannot be read */
unsigned trStorage[2];
char trEntry[256];               /* the entry just read */
char trName[256];                /* a row's name */
char trMove[1024];

int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

/* order of two names: by letter, upper case and lower case together */
int name_cmp(char *a, char *b)
{
    int i = 0;
    while (a[i] && lower(a[i]) == lower(b[i])) i++;
    int d = (lower(a[i]) & 255) - (lower(b[i]) & 255);
    if (d) return d;
    i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return (a[i] & 255) - (b[i] & 255);
}

/* the drives are FAT: names differing only in case are the same file */
int path_eq(char *a, char *b)
{
    int i = 0;
    while (a[i] && lower(a[i]) == lower(b[i])) i++;
    return lower(a[i]) == lower(b[i]);
}

/* the last component of a path */
char *base_name(char *p)
{
    int i = str_len(p);
    while (i > 0 && p[i - 1] != '/') i--;
    return p + i;
}

int ends_with(char *s, char *tail)
{
    int n = str_len(s);
    int k = str_len(tail);
    return n >= k && path_eq(s + n - k, tail);
}

void tree_name(int t, int i, char *out, int cap)
{
    vm_cstr(TR_NAMES(t), TR_NAME(t, i), out, cap);
}

/* The path of row i, or 0 if it does not fit in PATH_MAX. */
int tree_path(int t, int i, char *out)
{
    int up[64];
    int n = 0;
    int d = TR_DEPTH(t, i);
    while (d > 0) {
        if (n == 64) return 0;
        up[n++] = i;
        d--;
        while (TR_DEPTH(t, i) > d) i--;
    }
    tree_name(t, 0, out, PATH_MAX);
    int len = str_len(out);
    while (n > 0) {
        n--;
        tree_name(t, up[n], trName, 256);
        if (len + str_len(trName) + 2 > PATH_MAX) return 0;
        if (out[len - 1] != '/') str_cat(out, "/", PATH_MAX);
        str_cat(out, trName, PATH_MAX);
        len = str_len(out);
    }
    return 1;
}

/* the row after row i and everything in it */
int tree_end(int t, int i)
{
    int d = TR_DEPTH(t, i);
    i++;
    while (i < trCount[t] && TR_DEPTH(t, i) > d) i++;
    return i;
}

/* the folder holding row i */
int tree_parent(int t, int i)
{
    int d = TR_DEPTH(t, i);
    while (i > 0 && TR_DEPTH(t, i) >= d) i--;
    return i;
}

void tree_insert_row(int t, int at, char *name, int flags)
{
    int seg = TR_ROWS(t);
    int end = trCount[t] * 16;
    int from = at * 16;
    while (end > from) {
        int k = end - from;
        if (k > 1024) k = 1024;
        vm_read(seg, end - k, (unsigned char *)trMove, k);
        vm_write(seg, end - k + 16, (unsigned char *)trMove, k);
        end -= k;
    }
    int len = str_len(name) + 1;
    vm_write(TR_NAMES(t), trNameEnd[t], (unsigned char *)name, len);
    vm_w32(seg, from, trNameEnd[t]);
    vm_w32(seg, from + 4, flags);
    vm_w32(seg, from + 8, 0);
    vm_w32(seg, from + 12, 0);
    trNameEnd[t] += len;
    trCount[t]++;
    if (at <= trSel[t] && trCount[t] > 1) trSel[t]++;
    if (at < trTop[t]) trTop[t]++;
}

/* removes rows a..b-1 */
void tree_delete_rows(int t, int a, int b)
{
    int seg = TR_ROWS(t);
    int from = b * 16;
    int to = a * 16;
    int end = trCount[t] * 16;
    int n = b - a;
    if (n <= 0) return;
    while (from < end) {
        int k = end - from;
        if (k > 1024) k = 1024;
        vm_read(seg, from, (unsigned char *)trMove, k);
        vm_write(seg, to, (unsigned char *)trMove, k);
        from += k;
        to += k;
    }
    trCount[t] -= n;
    if (trSel[t] >= b) trSel[t] -= n;
    else if (trSel[t] >= a) trSel[t] = a < trCount[t] ? a : trCount[t] - 1;
    if (trTop[t] >= b) trTop[t] -= n;
    else if (trTop[t] > a) trTop[t] = a;
}

/* Starts reading folder row i (again). */
void tree_scan(int t, int i)
{
    int e = tree_end(t, i);
    int d = TR_DEPTH(t, i) + 1;
    int j;
    for (j = i + 1; j < e; j++)
        if (TR_DEPTH(t, j) == d) SET_TR_FLAGS(t, j, TR_FLAGS(t, j) & ~TR_SEEN);
    SET_TR_FLAGS(t, i, TR_FLAGS(t, i) | TR_OPEN | TR_SCAN);
    SET_TR_NEXT(t, i, 0);
    trPending[t] = 1;
}

/* Shows a folder: path is absolute, without a trailing '/' unless it is the
 * root of the drive. */
void tree_open(int t, char *path, unsigned storage, int dirsOnly)
{
    trCount[t] = 0;
    trNameEnd[t] = 0;
    trSel[t] = 0;
    trTop[t] = 0;
    trHint[t] = 0;
    trDirsOnly[t] = dirsOnly;
    trError[t] = 0;
    trStorage[t] = storage;
    tree_insert_row(t, 0, path, TR_DIR);
    tree_scan(t, 0);
}

void tree_close(int t, int i)
{
    tree_delete_rows(t, i + 1, tree_end(t, i));
    SET_TR_FLAGS(t, i, TR_FLAGS(t, i) & ~(TR_OPEN | TR_SCAN));
}

/* Reads every open folder again. */
void tree_refresh(int t)
{
    int i;
    for (i = 0; i < trCount[t]; i++) if (TR_FLAGS(t, i) & TR_OPEN) tree_scan(t, i);
}

/* Adds an entry to open folder row p, in order, if it is not there yet. */
void tree_add(int t, int p, char *name, int isDir)
{
    int d = TR_DEPTH(t, p) + 1;
    int lo = p + 1;
    int hi = tree_end(t, p);
    /* binary search over the direct children: lo and hi are always one, or the end */
    while (lo < hi) {
        int m = (lo + hi) / 2;
        while (TR_DEPTH(t, m) > d) m--;
        int fl = TR_FLAGS(t, m);
        int c;
        if ((fl & TR_DIR) != isDir) c = isDir ? -1 : 1;
        else {
            tree_name(t, m, trName, 256);
            c = name_cmp(name, trName);
        }
        if (c == 0) { SET_TR_FLAGS(t, m, fl | TR_SEEN); return; }
        if (c < 0) hi = m;
        else lo = tree_end(t, m);
    }
    tree_insert_row(t, lo, name, (d << 8) | (isDir ? TR_DIR : 0) | TR_SEEN);
}

/* Folder row p has been read to its end: entries not found are gone. */
void tree_scan_done(int t, int p)
{
    int i = p + 1;
    int d = TR_DEPTH(t, p);
    SET_TR_FLAGS(t, p, TR_FLAGS(t, p) & ~TR_SCAN);
    while (i < trCount[t] && TR_DEPTH(t, i) > d) {
        int e = tree_end(t, i);
        if (TR_FLAGS(t, i) & TR_SEEN) i = e;
        else tree_delete_rows(t, i, e);
    }
}

/* Reads one more directory entry; returns 0 when there is nothing to read. */
int tree_step(int t)
{
    char path[PATH_MAX];
    unsigned len = 0;
    unsigned type = 0;
    if (!trPending[t]) return 0;
    int p = trHint[t];
    if (p >= trCount[t] || !(TR_FLAGS(t, p) & TR_SCAN)) {
        for (p = 0; p < trCount[t]; p++) if (TR_FLAGS(t, p) & TR_SCAN) break;
        if (p >= trCount[t]) { trPending[t] = 0; return 0; }
        trHint[t] = p;
    }
    int k = TR_NEXT(t, p);
    int r = 0;
    if (tree_path(t, p, path)) r = narm_dir_entry(path, (unsigned)k, trEntry, 256, &len, &type, trStorage[t]);
    if (r < 0) {
        /* no card, or a read error: keep what is known */
        SET_TR_FLAGS(t, p, TR_FLAGS(t, p) & ~TR_SCAN);
        if (p == 0) trError[t] = 1;
        return 1;
    }
    if (p == 0) trError[t] = 0;
    if (r == 0) { tree_scan_done(t, p); return 1; }
    SET_TR_NEXT(t, p, k + 1);
    /* a name cut to 255 characters could not be opened anyway */
    if (r == 1 && trEntry[0] && !str_eq(trEntry, ".") && !str_eq(trEntry, "..") && (type || !trDirsOnly[t]))
        tree_add(t, p, trEntry, type ? TR_DIR : 0);
    return 1;
}

/* Reads for a few milliseconds. */
void tree_tick(int t)
{
    unsigned t0 = narm_millis();
    while (tree_step(t)) if (narm_millis() - t0 >= 8u) break;
}

/* A file was written: show it if its folder is open. */
void tree_note_file(int t, char *path, unsigned storage)
{
    char dir[PATH_MAX];
    char p[PATH_MAX];
    int i;
    if (!trCount[t] || storage != trStorage[t]) return;
    str_copy(dir, path, PATH_MAX);
    i = str_len(dir) - str_len(base_name(dir));
    if (i > 1) i--;
    dir[i] = 0;
    for (i = 0; i < trCount[t]; i++) {
        if (!(TR_FLAGS(t, i) & TR_OPEN)) continue;
        if (tree_path(t, i, p) && path_eq(p, dir)) { tree_add(t, i, base_name(path), 0); return; }
    }
}
