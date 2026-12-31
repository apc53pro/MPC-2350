// The C part of overlay/vm/awt.
#include "native.h"
#include "board/font.h"

static NativeResult letter(NativeCall *c) {         // (letter, the lower half)
    uint32_t v = c->args[0] < ' ' || c->args[0] > '~' ? '?' : c->args[0];
    const unsigned char *p = font[v - ' '] + (c->args[1] ? 8 : 0);
    uint64_t rows = 0;
    for (int i = 0; i < 8; ++i) rows = rows << 8 | p[i];
    return return_long(c, rows);
}
static NativeResult nothing(NativeCall *c) { (void)c; return NAT_DONE; }
static const NativeEntry table[] = {
    {"sun/awt/SunToolkit", "closeSplashScreen", NULL, nothing},{"vm/awt/ImagePen", "letter", NULL, letter}};
void native_awt_start(void) { native_table(table, sizeof table / sizeof *table); }
