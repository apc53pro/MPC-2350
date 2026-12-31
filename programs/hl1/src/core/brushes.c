#include "brushes.h"
#include "text_scan.h"
#include <string.h>

HlBrush brushes[MAX_BRUSHES];
int brush_count;

static int starts(const char *s, const char *with) { return !strncmp(s, with, strlen(with)); }

static uint8_t kind(const char *name, int render_mode, int render_amount, int spawnflags) {
    if (starts(name, "trigger_") || !strcmp(name, "func_monsterclip") || !strcmp(name, "env_bubbles") ||
        !strcmp(name, "func_friction")) return 0;
    if (!strcmp(name, "func_ladder")) return BRUSH_LADDER;
    uint8_t flags = 0;
    if (render_mode == 0 || render_amount > 0) flags |= BRUSH_DRAWN;
    if (!strcmp(name, "func_water")) return flags | BRUSH_LIQUID;
    if (!strcmp(name, "func_illusionary")) return flags;
    // Doors, trains and rotating brushes can be marked "not solid".
    if (starts(name, "func_door") && spawnflags & 8) return flags;
    if (!strcmp(name, "func_train") && spawnflags & 8) return flags;
    if (!strcmp(name, "func_rotating") && spawnflags & 64) return flags;
    return flags | BRUSH_SOLID;
}

void brush_shown(HlBrush *b, int render_mode, int amount, uint32_t color, int liquid) {
    enum { NORMAL, COLOR, TEXTURE, GLOW, HOLES, ADD };
    b->mix = render_mode == NORMAL || render_mode == HOLES ? MIX_SOLID : render_mode == ADD ? MIX_ADD : MIX_OVER;
    b->amount = (uint8_t)(b->mix == MIX_SOLID ? 255 : amount);
    if (render_mode == COLOR) { b->flags |= BRUSH_FLAT; b->color = color; }
    else if (render_mode == ADD || (b->mix == MIX_OVER && !liquid)) b->flags |= BRUSH_UNLIT;
}

void brushes_load(const HlMap *map) {
    char key[64], value[256], name[64] = "";
    int model = 0, mode = 0, amount = 0, spawnflags = 0, skin = 0;
    HlBrush b;
    const char *s = map->entities;
    brush_count = 0;
    memset(&b, 0, sizeof b);
    while ((s = scan_token(s, key, sizeof key))) {
        if (key[0] == '{' && !key[1]) {
            name[0] = 0;
            model = mode = amount = spawnflags = skin = 0;
            memset(&b, 0, sizeof b);
        } else if (key[0] == '}' && !key[1]) {
            if (model <= 0 || model >= (int)map->count[SEC_SUBMODELS] || brush_count >= MAX_BRUSHES) continue;
            b.model = (uint16_t)model;
            b.flags = kind(name, mode, amount, spawnflags);
            brush_shown(&b, mode, amount < 0 ? 0 : amount > 255 ? 255 : amount, 0, b.flags & BRUSH_LIQUID);
            if (b.flags & BRUSH_LADDER) b.contents = -16;
            if (b.flags & BRUSH_LIQUID) b.contents = (int8_t)(skin ? skin : -3);
            if (b.flags) brushes[brush_count++] = b;
        } else {
            if (!(s = scan_token(s, value, sizeof value))) return;
            if (!strcmp(key, "classname")) { memcpy(name, value, sizeof name); name[sizeof name - 1] = 0; }
            else if (!strcmp(key, "model")) model = value[0] == '*' ? scan_int(value + 1) : 0;
            else if (!strcmp(key, "origin")) scan_vector(value, b.origin);
            else if (!strcmp(key, "rendermode")) mode = scan_int(value);
            else if (!strcmp(key, "renderamt")) amount = scan_int(value);
            else if (!strcmp(key, "spawnflags")) spawnflags = scan_int(value);
            else if (!strcmp(key, "skin")) skin = scan_int(value);
        }
    }
}
