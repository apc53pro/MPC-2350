// Loads a .hlp package. The converter already checked every index inside it;
// this checks that the file is whole and is the version this program expects.
#include "arena.h"
#include "hl_map.h"
#include "text_scan.h"
#include "../platform/plat.h"
#include <string.h>

typedef struct { uint32_t magic, version, sections, bytes; } Header;
typedef struct { uint32_t id, offset, bytes, count; } Entry;
enum { MAGIC = 0x31504c48, VERSION = 1, READ_STEP = 256 * 1024 };

static const uint8_t record_bytes[MAP_SECTIONS + 1] = {
    0, sizeof(HlPlane), sizeof(HlVert), sizeof(HlFace), 2, sizeof(HlNode), sizeof(HlLeaf), sizeof(HlClipNode), 2,
    sizeof(HlTexInfo), 1, 1, sizeof(HlSubmodel), 2, sizeof(HlTexture), 1};

static PkgStatus attach(const uint8_t *file, const Header *h, HlMap *map) {
    const void **field = (const void **)map;        // the pointers are in section order
    const Entry *e = (const Entry *)(file + sizeof *h);
    uint32_t seen = 0;
    for (uint32_t i = 0; i < h->sections; ++i, ++e) {
        if (e->id < 1 || e->id > MAP_SECTIONS || seen >> e->id & 1) return PKG_DAMAGED;
        if (e->offset & 3 || e->offset > h->bytes || e->bytes > h->bytes - e->offset ||
            e->count != e->bytes / record_bytes[e->id] || e->bytes % record_bytes[e->id]) return PKG_DAMAGED;
        seen |= 1u << e->id;
        field[e->id - 1] = file + e->offset;
        map->count[e->id] = e->count;
    }
    if (seen != (1u << (MAP_SECTIONS + 1)) - 2 || !map->count[SEC_SUBMODELS] || !map->count[SEC_LEAFS] ||
        !map->count[SEC_ENTITIES] || map->entities[map->count[SEC_ENTITIES] - 1]) return PKG_DAMAGED;
    return PKG_OK;
}

PkgStatus map_load(const char *path, HlMap *map) {
    uint32_t bytes = 0, mark = arena_mark();
    Header h;
    memset(map, 0, sizeof *map);
    int result = plat_file_size(path, &bytes);
    if (result) return result == FILE_NOT_FOUND ? PKG_MISSING : PKG_CARD;
    if (bytes < sizeof h || plat_file_read(path, &h, 0, sizeof h) || h.magic != MAGIC) return PKG_DAMAGED;
    if (h.version != VERSION) return PKG_VERSION;
    if (h.bytes != bytes || h.sections != MAP_SECTIONS || bytes < sizeof h + MAP_SECTIONS * sizeof(Entry))
        return PKG_DAMAGED;
    uint8_t *file = arena_alloc(bytes);
    if (!file) return PKG_MEMORY;
    PkgStatus status = PKG_OK;
    for (uint32_t at = 0; at < bytes && status == PKG_OK; at += READ_STEP)
        if (plat_file_read(path, file + at, at, bytes - at < READ_STEP ? bytes - at : READ_STEP)) status = PKG_DAMAGED;
    if (status == PKG_OK) status = attach(file, &h, map);
    if (status != PKG_OK) {
        arena_release(mark);
        memset(map, 0, sizeof *map);
    }
    return status;
}

int map_entity_value(const HlMap *map, const char *classname, const char *key, char *value, int size) {
    char name[64], text[256];
    const char *s = map->entities;
    int match = 0, found = 0;
    while ((s = scan_token(s, name, sizeof name))) {
        if (!strcmp(name, "{")) { match = found = 0; continue; }
        if (!strcmp(name, "}")) { if (match && found) return 1; continue; }
        if (!(s = scan_token(s, text, sizeof text))) return 0;
        if (!strcmp(name, "classname")) match = !strcmp(text, classname);
        if (!strcmp(name, key)) {
            int n = 0;
            for (; text[n] && n < size - 1; ++n) value[n] = text[n];
            value[n] = 0;
            found = 1;
        }
    }
    return 0;
}
