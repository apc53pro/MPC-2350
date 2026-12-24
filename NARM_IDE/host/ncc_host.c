/* ncc_host.c: builds the on-board compiler as a PC program for testing.
 *
 *   gcc -O1 -fno-strict-aliasing -o ncc_host host/ncc_host.c
 *   ncc_host [--root DIR] [-I /inc] [-o /out.narm] [--stack N] [--heap N]
 *            [--name NAME] [--background] /input.c
 *
 * NARM paths ("/dir/file") resolve under the --root directory (default ".").
 * The storage argument of the narm_file_* calls is ignored.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char hostRoot[1024] = ".";

static void host_path(const char *p, char *out, size_t cap)
{
    snprintf(out, cap, "%s%s%s", hostRoot, p[0] == '/' ? "" : "/", p);
}

static int narm_file_size(const char *path, unsigned storage, unsigned *size_out)
{
    char hp[2048];
    (void)storage;
    host_path(path, hp, sizeof hp);
    FILE *f = fopen(hp, "rb");
    if (!f) return -3;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    *size_out = (unsigned)n;
    return 0;
}

static int narm_file_read(const char *path, void *buf, unsigned off, unsigned len, unsigned storage)
{
    char hp[2048];
    (void)storage;
    host_path(path, hp, sizeof hp);
    FILE *f = fopen(hp, "rb");
    if (!f) return -3;
    fseek(f, (long)off, SEEK_SET);
    size_t n = fread(buf, 1, len, f);
    fclose(f);
    return (int)n;
}

static int narm_file_write(const char *path, const void *buf, unsigned off, unsigned len, unsigned storage)
{
    char hp[2048];
    (void)storage;
    host_path(path, hp, sizeof hp);
    FILE *f = fopen(hp, "r+b");
    if (!f) f = fopen(hp, "w+b");
    if (!f) return -4;
    fseek(f, (long)off, SEEK_SET);
    size_t n = fwrite(buf, 1, len, f);
    fclose(f);
    return (int)n;
}

static int narm_file_create(const char *path, unsigned storage)
{
    char hp[2048];
    (void)storage;
    host_path(path, hp, sizeof hp);
    FILE *f = fopen(hp, "wb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static int narm_file_delete(const char *path, unsigned storage)
{
    char hp[2048];
    (void)storage;
    host_path(path, hp, sizeof hp);
    return remove(hp) == 0;
}

#include "../ncc/ncc.tch"

int main(int argc, char **argv)
{
    const char *in = 0;
    const char *out = 0;
    int i;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--root") && i + 1 < argc) snprintf(hostRoot, sizeof hostRoot, "%s", argv[++i]);
        else if (!strcmp(a, "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(a, "-I") && i + 1 < argc) {
            if (nccIncCount < NCC_MAX_INCDIRS) {
                ncc_strcpy(nccIncDir[nccIncCount], argv[++i], NCC_PATH_MAX);
                nccIncStorage[nccIncCount] = 0;
                nccIncCount++;
            } else i++;
        }
        else if (!strcmp(a, "--stack") && i + 1 < argc) nccStackBytes = (unsigned)strtoul(argv[++i], 0, 0);
        else if (!strcmp(a, "--heap") && i + 1 < argc) nccHeapBytes = (unsigned)strtoul(argv[++i], 0, 0);
        else if (!strcmp(a, "--name") && i + 1 < argc) ncc_strcpy(nccName, argv[++i], 64);
        else if (!strcmp(a, "--background")) nccBackground = 1;
        else if (!strcmp(a, "--legacy-float-literals")) nccLegacyFloat = 1;
        else if (a[0] == '-' && a[1]) { fprintf(stderr, "ncc_host: unknown option %s\n", a); return 2; }
        else in = a;
    }
    if (!in) { fprintf(stderr, "usage: ncc_host [--root DIR] [-I dir] [-o out.narm] input.c\n"); return 2; }
    char outBuf[NCC_PATH_MAX];
    if (!out) {
        ncc_strcpy(outBuf, (char *)in, NCC_PATH_MAX - 6);
        char *dot = strrchr(outBuf, '.');
        if (dot) *dot = 0;
        strcat(outBuf, ".narm");
        out = outBuf;
    }
    int ok = ncc_compile((char *)in, 0, (char *)out, 0);
    if (nccDiagLen) fputs(nccDiag, stderr);
    if (getenv("NCC_STATS"))
        fprintf(stderr, "stats: swap reads %u writes %u; files %d ids %d names %d macros %d macpool %d syms %d types %d members %d params %d labels %d fixups %d relocs %d text %d data %d bss %d\n",
                nccSwapReads, nccSwapWrites, fileCount, idCount, namePoolTop, macCount, macPoolTop, symCount, tyCount, memCount, paramTop, labCount, fxCount, relCount, nccTextLen, nccDataLen, nccBssLen);
    if (getenv("NCC_MAP")) {
        /* function map: text offset and name, in address order */
        FILE *mf = fopen(getenv("NCC_MAP"), "w");
        int s;
        for (s = 0; mf && s < symCount; s++)
            if (SYMKIND(s) == SK_FUNC && SYMADDR(s) >= 0) fprintf(mf, "%08x %s\n", SYMADDR(s), id_str(SYMNAME(s)));
        if (mf) fclose(mf);
    }
    if (getenv("NCC_GLOBALS")) {
        /* global objects: size, section (D data, B bss) and name */
        FILE *gf = fopen(getenv("NCC_GLOBALS"), "w");
        int s;
        for (s = 0; gf && s < symCount; s++)
            if (SYMKIND(s) == SK_GLOBAL && SYMSECT(s))
                fprintf(gf, "%d %c %s\n", TYSIZE(SYMTYPE(s)), SYMSECT(s) == SEC_BSS ? 'B' : 'D', id_str(SYMNAME(s)));
        if (gf) fclose(gf);
    }
    if (!ok) return 1;
    printf("%s: text %u, data %u, bss %u, image %u bytes\n", out, nccTextBytes, nccDataBytes, nccBssBytes, nccImageBytes);
    return 0;
}
